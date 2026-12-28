#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Select the restore's userspace target names without importing its hardware tree."""
import argparse
import struct
import time
from pathlib import Path


def profile(blob):
    if (len(blob) < 72 or len(blob) > 65536
            or struct.unpack_from("<4sII", blob) != (b"IDNT", 1, len(blob))):
        raise ValueError("Bad identity header")
    groups = []
    at = 72
    for count in struct.unpack_from("<4I", blob, 56):
        result = {}
        if count > 512:
            raise ValueError("Unexpected field count")
        for _ in range(count):
            if at + 36 > len(blob):
                raise ValueError("Truncated property")
            key, length = struct.unpack_from("<32sI", blob, at)
            at += 36
            key = key.rstrip(b"\0").decode("ascii")
            if at + length > len(blob) or key in result:
                raise ValueError("Invalid identity property")
            result[key] = blob[at:at + length]
            at += (length + 3) & ~3
        groups.append(result)
    if at != len(blob):
        raise ValueError("Trailing bytes")
    root, product = groups[:2]
    if (root.get("target-type") != b"N104\0" or root.get("model") != b"iPhone12,1\0"
            or product.get("sub-product-type") != root["model"]
            or product.get("unique-model") != b"N104AP\0"
            or not root.get("compatible", b"").startswith(product["unique-model"] + root["model"])):
        raise ValueError("Wrong restore target")
    lines = []
    for group, names in ((root, ("target-type", "model", "compatible")),
                         (product, ("unique-model", "sub-product-type"))):
        for name in names:
            value = group[name]
            if not 1 < len(value) <= 64 or not value.endswith(b"\0"):
                raise ValueError("Invalid target field")
            key = name.replace("-", "_")
            lines.append(f"static const uint8_t os_{key}[] = {{" + ",".join(map(str, value)) + "};")
    return "\n".join(lines) + "\n"


def stage_epoch(stage):
    # No RTC on this path. The first stage is built after the preferences
    # it contains. Use its time as a lower bound for the boot calendar.
    if stage.is_symlink() or not stage.is_file() or stage.stat().st_size != 4 << 20:
        raise ValueError("Expected the 4 MiB Pixel startup stage")
    when = int(stage.stat().st_mtime)
    if not 0 < when <= int(time.time()):
        raise ValueError("Invalid stage time")
    return f"#define CORAL_STAGE_EPOCH {when}ULL\n"


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("identity", type=Path)
    parser.add_argument("header", type=Path)
    parser.add_argument("--stage", type=Path)
    args = parser.parse_args()
    for src in (args.identity, args.stage):
        if src and (src.resolve() == args.header.resolve() or
                    (args.header.exists() and src.samefile(args.header))):
            parser.error("output aliases input")
    args.header.write_text(profile(args.identity.read_bytes()) + (stage_epoch(args.stage) if args.stage else ""))
