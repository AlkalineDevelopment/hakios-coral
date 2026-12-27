"""Check the target-name selection and minimum evidence for timed RAM startup."""
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from startup_vm import FRAME, check_log, check_view
from target_profile import profile
from ios_sparse import neighbors


def target_blob(target=b"N104\x00"):
    root = [(b"target-type", target), (b"model", b"iPhone12,1\0"),
            (b"compatible", b"N104AP\0iPhone12,1\0AppleARM\0"),
            (b"serial-number", b"test-only\0")]
    product = [(b"unique-model", b"N104AP\0"), (b"sub-product-type", b"iPhone12,1\0")]
    data = bytes(44) + struct.pack("<4I", len(root), len(product), 0, 0)
    for key, value in root + product:
        data += struct.pack("<32sI", key, len(value)) + value + bytes(-len(value) % 4)
    return struct.pack("<4sII", b"IDNT", 1, 12 + len(data)) + data


class Startup(unittest.TestCase):
    def test_blank_or_short_console_is_not_evidence(self):
        for frame in (b"", bytes(FRAME), bytes([255]) * FRAME):
            with self.assertRaises(ValueError):
                check_view(frame)

    def test_screen_evidence(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "startup"
            subprocess.run(["clang", "-std=c11", "-O1", "-Wall", "-Wextra", "-Werror",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            Path(__file__).with_name("startup.c"), "-o", exe], check=True)
            subprocess.run([exe], check=True)

    def test_neighbors(self):
        blocks = {0, 5, 6, 11}
        self.assertEqual(neighbors(blocks, 12, 1), {0, 1, 4, 5, 6, 7, 10, 11})
        self.assertEqual(neighbors(blocks, 12, 3), set(range(12)))
        self.assertEqual(blocks, {0, 5, 6, 11})
        for bad in (-1, 65):
            with self.assertRaises(ValueError):
                neighbors(blocks, 12, bad)

    def test_only_selected_properties(self):
        header = profile(target_blob())
        self.assertEqual(header.count("static const uint8_t"), 5)
        for name in ("target_type", "model", "compatible", "unique_model", "sub_product_type"):
            self.assertIn(f"os_{name}[]", header)
        self.assertNotIn("serial", header)
        self.assertNotIn(",".join(map(str, b"test-only")), header)

    def test_reject_wrong_restore_or_truncated_fields(self):
        raw = target_blob()
        for malformed in (raw[:71], raw[:-1], raw + b"x", target_blob(b"VOID\0"),
                          raw.replace(b"iPhone12,1", b"iPhone00,0"), raw.replace(b"N104AP", b"BADBAD")):
            with self.assertRaises(ValueError):
                profile(malformed)

    def test_startup_log(self):
        markers = [
            "CORAL STARTUP RESET ARMED 180", "CORAL STAGE PID 1", "CORAL KERNEL mask=63",
            "CORAL PROFILE PASS", "CORAL RELEASE 27.2.1 / 24B156",
            "CORAL VOLUMES stage=7 error=0 readonly=3 matched=15 total=15 bytes=9160110",
            "CORAL VOLUMES PASS", "CORAL STAGE exec /sbin/launchd",
            "Darwin Bootstrapper Version 7", "CORAL STARTUP DEADLINE",
        ]
        log = "\r\n".join(markers)
        check_log(log)
        for item in markers:
            with self.assertRaises(ValueError):
                check_log(log.replace(item, ""))
        for fault in ("coral: missing APFS block 2", "panic(cpu", "CORAL RESET REQUEST",
                      "CORAL STAGE ERROR", "CORAL VOLUMES FAILED",
                      "rebooting due to critical process crashes: runningboardd",
                      "com.apple.xpc.launchd|date (shutdown) <Notice>: shutdown COMMITTED",
                      "[Event: shutdown] shutdown BEGIN_SHUTDOWN"):
            with self.assertRaises(ValueError):
                check_log(log + "\n" + fault)


if __name__ == "__main__":
    unittest.main()
