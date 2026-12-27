#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise VM evidence reporting entirely in memory."""

import hashlib
import io
import json
import struct
import sys
import unittest
import zlib
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from vm_evidence import capture_info, main, report

BOOT = (
    b"Darwin Kernel Version 25.0.0\r\r\nBSD root: md0, major 1, minor 0\r\n"
    b"CORAL STAGE PID 1\nCORAL VOLUMES PASS\nCORAL STAGE exec /sbin/launchd\n"
    b"com.apple.xpc.launchd|2026-12-26 17:31:17.123 <Notice>: Darwin Bootstrapper Version 7.0.0\n"
)
SENDERS = b"backboardd[52] <Notice>: hello\nDec 26 17:32:00 vm SpringBoard[93]: hello\n"
PANIC = (
    b"panic(cpu 0 caller 0xabcd):  launchd_cache_loader[24] exited -- private detail\n"
)
PPM = b"P6\n2 1\n255\n\x20\x00\x00\xff\xff\xff"


def png(rows, color=2):
    def chunk(kind, data):
        return (
            struct.pack(">I", len(data))
            + kind
            + data
            + struct.pack(">I", zlib.crc32(kind + data))
        )

    header = struct.pack(">IIBBBBB", 2, 2, 8, color, 0, 0, 0)
    return (
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", header)
        + chunk(b"IDAT", zlib.compress(rows))
        + chunk(b"IEND", b"")
    )


class SerialTests(unittest.TestCase):
    def test_paths_requests_and_exit_messages_are_not_senders(self):
        data = BOOT + (
            b"CORAL CHECK /System/Library/CoreServices/SpringBoard.app/SpringBoard\n"
            b"CORAL CHECK /usr/libexec/backboardd\n"
            b"SKIPPED: /private/var/mobile/Library/SpringBoard\n"
            b"SpringBoard[54] exited\nlaunchd[1]: starting backboardd[55]: failed\n"
            b"Lock screen displayed\n"
        )
        result = report(data, capture_info(PPM))
        self.assertEqual(result["outcome"], "unknown")
        self.assertEqual(result["milestones"], report(BOOT, {})["milestones"])
        self.assertEqual(result["milestones"]["launchd_banner"], 6)

    def test_policy_banner_list_paths_and_abort_are_separate(self):
        policy = (
            b"Security policy loaded: Apple Mobile File Integrity (stand-in) (AMFI)\r\n"
        )
        task = (
            b"com.apple.xpc.launchd|2026-12-26 17:31:31.123 (launchd_cache_loader) "
            b"<Notice>[System Event] [INFO] Doing boot task\r\n"
        )
        paths = b"Code: /System/Library/xpc/launchd.plist Sig: /System/Library/xpc/launchd.plist.sig\n"
        abort = b"abort: Unable to find AMFI\r\r\n"
        data = policy + BOOT + task + paths
        for later in (b"", PANIC + abort, b"log: " + abort):
            found = report(data + later, {})["milestones"]
            self.assertNotIn("amfi_lookup_abort", found)
        result = report(data + abort + PANIC, {})
        self.assertEqual(result["outcome"], "early_abort")
        names = (
            "amfi_standin_banner",
            "cache_loader_task",
            "job_list_paths",
            "amfi_lookup_abort",
        )
        self.assertEqual([result["milestones"][name] for name in names], [1, 8, 9, 10])
        self.assertNotIn("job_list_paths", report(BOOT + abort, {})["milestones"])

    def test_first_panic_only(self):
        result = report(BOOT + PANIC + BOOT + SENDERS, capture_info(PPM))
        self.assertEqual(result["outcome"], "early_abort")
        self.assertEqual(result["stop"], {"reason": "loader_exit_panic", "line": 7})
        self.assertNotIn("springboard_sender", result["milestones"])
        other = report(b"panic(cpu 1): elsewhere\n" + PANIC, {})
        self.assertEqual(other["stop"], {"reason": "panic", "line": 1})
        self.assertEqual(other["outcome"], "stopped")

    def test_double_panic_prefix_from_multicore_guest(self):
        result = report(BOOT + b"panic(cpu 2 caller 0x01): " + PANIC, {})
        self.assertEqual(result["stop"]["reason"], "loader_exit_panic")

    def test_control_markers_override_candidate(self):
        for marker in (
            b"a shell on the console: help lists what it can do",
            b"sh-3.2# ",
            b"draw: a picture of 1125 x 2436 on the screen: surface 1, swap 1",
            b"CORAL IOSURFACE SWAP PASS",
            b"Showing fallback UI",
            b"SpringBoard[93] <Notice>: Using fallback UI",
            b"Setup[93] <Notice>: hello",
        ):
            with self.subTest(marker=marker):
                result = report(BOOT + SENDERS + marker, capture_info(PPM))
                self.assertEqual(result["outcome"], "control_or_fallback")

    def test_stage_error_and_later_dump_are_distinct(self):
        result = report(b"CORAL STAGE ERROR\n" + BOOT + SENDERS, capture_info(PPM))
        self.assertEqual(result["outcome"], "early_abort")
        self.assertEqual(result["milestones"], {})
        self.assertEqual(result["stop"]["reason"], "stage_error")

    def test_review_requires_ordered_senders_and_nonuniform_image(self):
        result = report(BOOT + SENDERS, capture_info(PPM))
        self.assertEqual(result["outcome"], "candidate_for_review")
        self.assertEqual(result["lock_screen"], "unverified")
        for data in (
            b"",
            SENDERS + BOOT,
            BOOT + SENDERS.splitlines()[0],
            BOOT + BOOT + SENDERS,
            BOOT + SENDERS + PANIC,
        ):
            with self.subTest(data=data):
                self.assertNotEqual(
                    report(data, capture_info(PPM))["outcome"], "candidate_for_review"
                )
        for image in (b"", PPM[:-6] + bytes(6)):
            self.assertEqual(
                report(BOOT + SENDERS, capture_info(image))["outcome"], "unknown"
            )

    def test_cli_sanitizes_and_hashes_originals(self):
        argv = ["vm_evidence.py", "/private/serial", "--capture", "/private/screen"]
        data = BOOT + b"\xffprivate\n" + PANIC
        with (
            patch.object(sys, "argv", argv),
            patch("sys.stdout", new_callable=io.StringIO) as out,
            patch.object(Path, "read_bytes", side_effect=[data, PPM]),
        ):
            self.assertEqual(main(), 0)
            result = json.loads(out.getvalue())
            self.assertNotIn("private", out.getvalue())
            self.assertEqual(result["serial_sha256"], hashlib.sha256(data).hexdigest())
            self.assertEqual(
                result["capture"]["sha256"], hashlib.sha256(PPM).hexdigest()
            )

    def test_unreadable_capture_preserves_serial_report(self):
        with (
            patch.object(sys, "argv", ["vm", "log", "--capture", "missing"]),
            patch("sys.stdout", new_callable=io.StringIO) as out,
            patch.object(
                Path, "read_bytes", side_effect=[BOOT + SENDERS, FileNotFoundError()]
            ),
        ):
            self.assertEqual(main(), 2)
            result = json.loads(out.getvalue())
            self.assertEqual(result["capture"]["status"], "unreadable")
            self.assertEqual(result["outcome"], "unknown")


class ImageTests(unittest.TestCase):
    def test_original_pixel_bytes(self):
        for image in (
            PPM,
            png(b"\x00" * 13 + b"\xff"),
            png(b"\x00" * 17 + b"\xff", color=6),
        ):
            result = capture_info(image)
            self.assertEqual(result["status"], "present")
            self.assertFalse(result["solid"])
        # Uniform RGB with Sub and Up filters.
        self.assertTrue(
            capture_info(png(b"\x01abc" + bytes(3) + b"\x02" + bytes(6)))["solid"]
        )

    def test_truncated_corrupt_unsupported_or_extra_bytes(self):
        frame = png(bytes(14))
        for bad in (
            PPM[:-1],
            PPM + b"!",
            b"not a picture",
            frame[:33],
            frame[:-1],
            frame[:-1] + b"x",
            frame + b"!",
            png(bytes(13)),
            png(bytes(15)),
            png(b"\x05" + bytes(13)),
            png(bytes(14), color=3),
        ):
            with self.subTest(image=bad):
                self.assertEqual(capture_info(bad)["status"], "invalid_or_unsupported")


if __name__ == "__main__":
    unittest.main()
