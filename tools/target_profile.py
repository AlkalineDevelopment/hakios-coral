#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Select the restore's userspace target names without importing its hardware tree."""
import argparse
import hashlib
import os
import re
import stat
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
    # Twenty bytes that MGIsDeviceOfType compares. Without them CoreMotion and
    # locationd find an unknown model, one that has no sensors.
    if len(product.get("product-id", b"")) != 20:
        raise ValueError("Expected the model's product-id")
    lines.append("static const uint8_t os_product_id[] = {" + ",".join(map(str, product["product-id"])) + "};")
    return "\n".join(lines) + "\n" + screen(blob, product)


def screen(blob, product):
    """The restore's screen and the /product artwork class MobileGestalt holds it against."""
    size = struct.unpack_from("<3I", blob, 44)
    if size != (828, 1792, 2):
        raise ValueError("Expected the iPhone 11 screen")
    artwork = {k: v for k, v in product.items() if k.startswith("artwork-")}
    if (artwork.get("artwork-scale-factor") != struct.pack("<I", size[2])
            or artwork.get("artwork-device-subtype") != struct.pack("<I", size[1])):
        raise ValueError("Artwork class does not match the screen")
    # The surfaces are eight-bit BGRA. HakiOS replaces the wide gamut too:
    # with P3 iOS asks for ten-bit surfaces that nothing here can draw.
    if "artwork-display-gamut" in artwork:
        artwork["artwork-display-gamut"] = b"sRGB\0"
    if len(artwork) > 16 or any(not 0 < len(v) <= 64 or not re.fullmatch(r"[a-z0-9-]{1,31}", k)
                                for k, v in artwork.items()):
        raise ValueError("Unexpected artwork properties")
    rows = [f"#define OS_SCREEN {{{size[0]},{size[1]}}}", f"#define OS_SCREEN_SCALE {size[2]}",
            "#define OS_ARTWORK(X) \\"]
    rows += [f'    X("{k}", {",".join(map(str, v))}) \\' for k, v in sorted(artwork.items())]
    return "\n".join(rows) + "\n\n"


def stage_epoch(stage):
    # No RTC on this path. The first stage is built after the preferences
    # it contains. Use its time as a lower bound for the boot calendar.
    # 16 MiB with the Metal plug-in. ios-stage.sh fixes either size.
    if stage.is_symlink() or not stage.is_file() or stage.stat().st_size not in (4 << 20, 16 << 20):
        raise ValueError("Expected the 4 or 16 MiB Pixel startup stage")
    when = int(stage.stat().st_mtime)
    if not 0 < when <= int(time.time()):
        raise ValueError("Invalid stage time")
    return f"#define CORAL_STAGE_EPOCH {when}ULL\n"


def lab_unit(path, create=False):
    """Stable local input to XNU's platform UUID. Independent of boot entropy."""
    if create:
        try:
            fd = os.open(path, os.O_CREAT | os.O_EXCL | os.O_WRONLY, 0o600)
        except FileExistsError:
            pass
        else:
            with os.fdopen(fd, "wb") as f:
                f.write(os.urandom(8))
    with os.fdopen(os.open(path, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK), "rb") as f:
        info = os.fstat(f.fileno())
        if (not stat.S_ISREG(info.st_mode) or info.st_size != 8 or info.st_nlink != 1
                or info.st_uid != os.getuid() or info.st_mode & 0o077):
            raise ValueError("Expected one private eight-byte Coral lab unit file")
        data = f.read(9)
    if len(data) != 8 or data in (bytes(8), b"\xff" * 8):
        raise ValueError("Invalid Coral lab unit")
    # The direct loader has no attached radio. Keep the two address
    # lookups local, stable across rebuilds, and independent of /chosen's
    # random seed. The serial is explicitly a lab label, never a device ID.
    digest = hashlib.sha256(b"coral-lab-v1\0" + data).digest()
    wifi = bytes([0x02]) + digest[:5]
    bluetooth = bytes([0x06]) + digest[5:10]
    label = "LAB" + digest[10:15].hex().upper()[:9]
    return (f"#define CORAL_LAB_UNIT 0x{int.from_bytes(data, 'little'):016x}ULL\n"
            f'#define CORAL_LAB_LABEL "{label}"\n'
            "#define CORAL_LAB_WIFI {" + ",".join(map(str, wifi)) + "}\n"
            "#define CORAL_LAB_BT {" + ",".join(map(str, bluetooth)) + "}\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("identity", type=Path)
    parser.add_argument("header", type=Path)
    parser.add_argument("--stage", type=Path)
    parser.add_argument("--unit", type=Path)
    parser.add_argument("--create-unit", action="store_true")
    args = parser.parse_args()
    if bool(args.unit) != bool(args.stage) or (args.create_unit and not args.unit):
        parser.error("direct Pixel startup requires both --stage and --unit")
    for src in (args.identity, args.stage, args.unit):
        if src and (src.resolve() == args.header.resolve() or
                    (src.exists() and args.header.exists() and src.samefile(args.header))):
            parser.error("output aliases input")
    content = profile(args.identity.read_bytes())
    if args.stage:
        content += stage_epoch(args.stage) + lab_unit(args.unit, args.create_unit)
    args.header.write_text(content)
