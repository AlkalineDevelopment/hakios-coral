#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Summarize one VM serial log and an optional original QEMU P6 or PNG capture.

Only visual inspection can establish what was displayed. Digests identify the
supplied bytes, without authenticating the source or connecting two files.
Exit 0 means a report was made, even for a panic. Input errors return 2.
"""

import argparse
import hashlib
import json
import re
import struct
import zlib
from pathlib import Path

MARKERS = {
    "kernel_banner": r"Darwin Kernel Version [0-9]",
    "bsd_root": r"BSD root: \S+",
    "amfi_standin_banner": (
        r"Security policy loaded: Apple Mobile File Integrity \(stand-in\) \(AMFI\)$"
    ),
    "stage_pid1": r"CORAL STAGE PID 1$",
    "volume_pass_marker": r"CORAL VOLUMES PASS$",
    "launchd_exec_request": r"CORAL STAGE exec /sbin/launchd$",
    "launchd_banner": (
        r"(?:com\.apple\.xpc\.launchd\|[0-9:. -]+<Notice>: )?"
        r"Darwin Bootstrapper Version [0-9]"
    ),
    "cache_loader_task": (
        r"com\.apple\.xpc\.launchd\|[0-9:. -]+\(launchd_cache_loader\) <Notice>"
        r".*Doing boot task$"
    ),
    # A diagnostic naming two paths says nothing about signature acceptance.
    "job_list_paths": (
        r"Code: /System/Library/xpc/launchd\.plist Sig: /System/Library/xpc/launchd\.plist\.sig$"
    ),
    "amfi_lookup_abort": r"abort: Unable to find AMFI$",
    "shell_banner": r"a shell on the console:",
    "shell_prompt": r"(?:-?(?:sh|bash|zsh)(?:-[\d.]+)?|root@\S+)[#$](?: |$)",
    "draw_marker": r"CORAL IOSURFACE SWAP PASS$|draw: a picture of \d+ x \d+ on the screen:",
    "fallback_marker": r"(?i)(?:showing |using |starting )?fallback (?:UI|screen)(?:$|:| active)",
}
MARKERS = {name: re.compile(pattern) for name, pattern in MARKERS.items()}
CONTROL = {
    "shell_banner",
    "shell_prompt",
    "draw_marker",
    "fallback_marker",
    "setup_sender",
}
# Match the sender field only. Files, launch requests and exit records do not
# establish that a process emitted a message, much less that it drew anything.
SENDER = re.compile(
    r"(?:[A-Z][a-z]{2} +\d{1,2} \d\d:\d\d:\d\d \S+ )?"
    r"(SpringBoard|backboardd|Setup|PurpleBuddy)\[(?:[2-9]|[1-9]\d+)\] *(?:<\w+>)?: +(?=\S)"
)
STOPS = {
    "loader_exit_panic": re.compile(
        r"(?:panic\(cpu [^)]+\): +){1,2}launchd_cache_loader\[\d+\] exited\b"
    ),
    "panic": re.compile(r"panic\(|Debugger message: panic"),
    "stage_error": re.compile(
        r"CORAL (?:STAGE ERROR|VOLUMES FAILED)|coral: missing APFS block"
    ),
}


def serial_events(data):
    """Return the first observed line of each milestone, excluding panic replay."""
    seen = {}
    for number, raw in enumerate(data.split(b"\n"), 1):
        line = raw.decode("utf-8", "replace").strip()
        for reason, pattern in STOPS.items():
            if pattern.match(line):
                return seen, {"reason": reason, "line": number}
        for name, pattern in MARKERS.items():
            if pattern.match(line):
                if name == "kernel_banner" and name in seen:
                    return seen, {"reason": "another_boot", "line": number}
                seen.setdefault(name, number)
        sender = SENDER.match(line)
        if sender:
            name = "setup" if sender[1] == "PurpleBuddy" else sender[1].lower()
            seen.setdefault(name + "_sender", number)
            if MARKERS["fallback_marker"].match(line[sender.end() :]):
                seen.setdefault("fallback_marker", number)
    return seen, None


def png_info(data):
    """Validate a complete noninterlaced 8-bit RGB/RGBA QEMU PNG."""
    pos = 8
    compressed = bytearray()
    while pos + 12 <= len(data):
        size, kind = struct.unpack_from(">I4s", data, pos)
        end = pos + 8 + size
        if (
            end + 4 > len(data)
            or zlib.crc32(data[pos + 4 : end]) != struct.unpack_from(">I", data, end)[0]
        ):
            raise ValueError
        if pos == 8:
            if kind != b"IHDR" or size != 13:
                raise ValueError
            w, h, depth, color, comp, filt, interlace = struct.unpack_from(
                ">IIBBBBB", data, pos + 8
            )
            if not (0 < w <= 8192 and 0 < h <= 8192 and w * h <= 16_777_216):
                raise ValueError
            if depth != 8 or color not in (2, 6) or comp or filt or interlace:
                raise ValueError
            channels = 3 if color == 2 else 4
        elif kind == b"IDAT":
            compressed.extend(data[pos + 8 : end])
        elif kind == b"IEND" and not size and end + 4 == len(data):
            break
        elif compressed or not kind[:1].islower():
            raise ValueError
        pos = end + 4
    else:
        raise ValueError

    stride = 1 + w * channels
    decoder = zlib.decompressobj()
    rows = decoder.decompress(compressed, stride * h + 1)
    if (
        not decoder.eof
        or decoder.unused_data
        or len(rows) != stride * h
        or max(rows[::stride]) > 4
    ):
        raise ValueError

    # For a solid image the first pixel is literal under every PNG filter.
    # Compare encoded scanlines against that constant without editing pixels.
    pixel = rows[1 : 1 + channels]
    half = bytes((x + 1) // 2 for x in pixel)
    zeros = bytes((w - 1) * channels)
    first = (pixel * w, pixel + zeros, pixel * w, pixel + half * (w - 1), pixel + zeros)
    empty = bytes(stride - 1)
    later = (pixel * w, pixel + zeros, empty, half + zeros, empty)
    solid = all(
        rows.startswith((later if i else first)[rows[i]], i + 1)
        for i in range(0, len(rows), stride)
    )
    return w, h, solid


def capture_info(data):
    info = {
        "sha256": hashlib.sha256(data).hexdigest(),
        "status": "invalid_or_unsupported",
    }
    ppm = re.match(rb"P6\s+(\d{1,6})\s+(\d{1,6})\s+255(?:\r\n|\s)", data)
    if ppm:
        w, h = map(int, ppm.groups())
        pixels = data[ppm.end() :]
        if not w * h or len(pixels) != w * h * 3:
            return info
        solid = pixels.count(pixels[:3]) == w * h
    elif data.startswith(b"\x89PNG\r\n\x1a\n"):
        try:
            w, h, solid = png_info(data)
        except (ValueError, zlib.error):
            return info
    else:
        return info
    return dict(
        info,
        status="present",
        format="ppm" if ppm else "png",
        width=w,
        height=h,
        solid=solid,
    )


def report(serial, capture):
    seen, stop = serial_events(serial)
    kernel = seen.get("kernel_banner", 0)
    launchd = seen.get("launchd_banner", 0)
    ui = (seen.get("springboard_sender", 0), seen.get("backboardd_sender", 0))
    outcome = "unknown"
    if stop:
        outcome = "stopped"
        if not any(ui) and stop["reason"] in ("loader_exit_panic", "stage_error"):
            outcome = "early_abort"
    elif CONTROL.intersection(seen):
        outcome = "control_or_fallback"
    elif capture.get("solid") is False and 0 < kernel < launchd < min(ui):
        outcome = "candidate_for_review"
    return {
        "serial_sha256": hashlib.sha256(serial).hexdigest(),
        "milestones": seen,
        "stop": stop,
        "capture": capture,
        "outcome": outcome,
        "lock_screen": "unverified",
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("serial", type=Path)
    parser.add_argument("--capture", type=Path)
    args = parser.parse_args()
    try:
        serial = args.serial.read_bytes()
    except OSError:
        print(json.dumps({"error": "unreadable_serial"}))
        return 2
    capture = {"status": "not_supplied"}
    if args.capture:
        try:
            capture = capture_info(args.capture.read_bytes())
        except OSError:
            capture = {"status": "unreadable"}
    print(json.dumps(report(serial, capture), sort_keys=True))
    return 2 if args.capture and capture["status"] != "present" else 0


if __name__ == "__main__":
    raise SystemExit(main())
