#!/usr/bin/env python3
"""Package and audit an unsigned Android v2 boot image. Never contacts a device."""

import argparse
import gzip
import os
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

from inputs import GOOGLE, LAB, require, sha, verify

PAGE = 4096
PARTITION = 64 * 1024 * 1024
OUT = LAB / "artifacts"


def padded(n):
    return (n + PAGE - 1) & -PAGE


def ramdisk():
    # Empty newc archive. Avoid a variable timestamp or host OS byte in gzip.
    name = b"TRAILER!!!\0"
    fields = (0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, len(name), 0)
    cpio = b"070701" + b"".join(b"%08x" % i for i in fields) + name
    compressed = gzip.compress(cpio + bytes(-len(cpio) % 4), mtime=0)
    return compressed[:9] + b"\xff" + compressed[10:]


def trees():
    return (GOOGLE / "sm8150-v2.dtb").read_bytes() + (
        GOOGLE / "sm8150.dtb"
    ).read_bytes()


def audit(path, image):
    raw = path.read_bytes()
    require(
        len(raw) == PARTITION and raw[:8] == b"ANDROID!", "wrong image size or magic"
    )
    kernel, address, rd, rdaddr, second, secondaddr, tags, page, version = (
        struct.unpack_from("<9I", raw, 8)
    )
    require(
        (page, version, address, rdaddr, second, secondaddr, tags)
        == (PAGE, 2, 0x8000, 0x1000000, 0, 0, 0x100),
        "unexpected v2 header",
    )
    require(
        raw[64:576].rstrip(b"\0") == b"console=null" and not any(raw[608:1632]),
        "unexpected Android arguments",
    )
    recovery_size, recovery_offset, header, dt_size, dt_address = struct.unpack_from(
        "<IQIIQ", raw, 1632
    )
    require(
        (recovery_size, recovery_offset, header, dt_address) == (0, 0, 1660, 0x1F00000),
        "wrong DTB placement or header length",
    )
    rd_base = PAGE + padded(kernel)
    dt_base = rd_base + padded(rd)
    end = dt_base + padded(dt_size)
    require(end < PARTITION - PAGE, "sections outside partition")
    compressed = raw[PAGE : PAGE + kernel]
    require(
        compressed[:5] == bytes.fromhex("04224d1864"),
        "expected independent LZ4 frame with checksum",
    )
    # Only decode our bounded build. Do not accept another compressed stream here.
    require(compressed == compress(image), "kernel differs from build")
    unpacked = subprocess.check_output(["lz4", "-qd", "-c"], input=compressed)
    require(
        unpacked == image and 64 <= len(unpacked) <= PARTITION,
        "kernel round trip failed",
    )
    require(
        unpacked[56:60] == b"ARM\x64"
        and struct.unpack_from("<QQQ", unpacked, 8) == (0x80000, len(unpacked), 10),
        "bad arm64 Image",
    )
    require(raw[rd_base : rd_base + rd] == ramdisk(), "nonempty or invalid ramdisk")
    require(
        raw[dt_base : dt_base + dt_size] == trees(), "DTBs differ or order reversed"
    )
    require(raw[-64:-60] == b"AVBf", "missing AVB footer")
    orig, offset, size = struct.unpack_from(">QQQ", raw, len(raw) - 52)
    require(
        orig == end and end == offset and 256 <= size <= PARTITION - 64 - offset,
        "bad footer offsets",
    )
    require(
        raw[offset : offset + 4] == b"AVB0"
        and struct.unpack_from(">I", raw, offset + 28)[0] == 0,
        "expected explicitly unsigned metadata",
    )
    with tempfile.TemporaryDirectory() as d:
        boot = Path(d) / "boot.img"
        boot.write_bytes(raw)
        subprocess.run(
            [sys.executable, GOOGLE / "avbtool.py", "verify_image", "--image", boot],
            check=True,
        )
    print(f"PASS {path.name} | {len(raw)} bytes | sha256 {sha(raw)}")
    return unpacked


def compress(image):
    return subprocess.check_output(
        ["lz4", "-q", "-B7", "-BI", "--single-thread", "-c"], input=image
    )


def build(kind, check_only):
    verify()
    root = OUT / kind
    data = (root / "Image").read_bytes()
    require(64 <= len(data) <= PARTITION, "invalid Image length")
    path = root / f"coral-{kind}.img"
    if check_only:
        audit(path, data)
        return
    with tempfile.TemporaryDirectory(dir=root) as tmp:
        td = Path(tmp)
        boot = td / "boot.img"
        (td / "Image.lz4").write_bytes(compress(data))
        (td / "empty.cpio.gz").write_bytes(ramdisk())
        (td / "trees").write_bytes(trees())
        subprocess.run(
            [
                sys.executable,
                GOOGLE / "mkbootimg.py",
                "--header_version",
                "2",
                "--base",
                "0",
                "--pagesize",
                str(PAGE),
                "--kernel",
                td / "Image.lz4",
                "--ramdisk",
                td / "empty.cpio.gz",
                "--dtb",
                td / "trees",
                "--os_version",
                "13.0.0",
                "--os_patch_level",
                "2022-10",
                "--cmdline",
                "console=null",
                "-o",
                boot,
            ],
            check=True,
        )
        # A hash for integrity, no signature. This is only for owner-unlocked test hardware.
        subprocess.run(
            [
                sys.executable,
                GOOGLE / "avbtool.py",
                "add_hash_footer",
                "--image",
                boot,
                "--partition_name",
                "boot",
                "--partition_size",
                str(PARTITION),
                "--algorithm",
                "NONE",
                "--salt",
                b"hakios-coral-dev".hex(),
                "--prop",
                "com.android.build.boot.os_version:13",
                "--prop",
                "com.android.build.boot.security_patch:2022-10-05",
                "--prop",
                f"com.android.build.boot.fingerprint:experimental/coral/coral:13/HAKIOS_{kind.upper()}/1:userdebug/test-keys",
            ],
            check=True,
        )
        recovered = audit(boot, data)
        (root / "Image.audited").write_bytes(recovered)
        boot.replace(path)
        print(path)


if __name__ == "__main__":
    os.umask(0o077)
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true")
    parser.add_argument(
        "--kind",
        choices=(
            "probe",
            "xnu",
            "buttons",
            "se4",
            "ftm5",
            "input",
            "soc",
            "smp2",
            "smp4",
            "smp8",
            "prime",
            "system",
            "touch",
            "registers",
            "gpt",
            "platform",
            "banks",
            "panel",
        ),
        default="probe",
    )
    args = parser.parse_args()
    build(args.kind, args.check)
