#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Build the loader's device tree for both screens around a synthetic kernel.

Needs HakiOS common at the pinned revision (HAKIOS) for the boot headers and
mkpayload.py. lab/verify.sh runs the same C test with the real kernel.
"""
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile
import time
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / "tools"), str(ROOT / "tests")]
from target_profile import lab_unit, profile, stage_epoch
from test_startup import target_blob

LAB = Path(os.environ.get("CORAL_LAB", "~/Developer/coral-lab")).expanduser()
BOOT = Path(os.environ.get("HAKIOS", LAB / "hakios-dev")) / "arch/arm64/boot"


def constant(name):
    text = (BOOT / "src/conventions.h").read_text()
    return int(re.search(rf"^#define {name}\s+(0x[0-9A-Fa-f]+)ULL", text, re.M)[1], 16)


def kernel():
    """Three segments, with the entry point in the only executable one."""
    page = constant("PAGE_SIZE_MAX")
    start = constant("KERNEL_VIRT_BASE") + constant("KERNEL_LINK_OFFSET") + page
    commands = b""
    for i, (name, prot) in enumerate(((b"__TEXT", 1), (b"__TEXT_EXEC", 5), (b"__DATA", 3))):
        commands += struct.pack("<II16s4Q4I", 0x19, 72, name, start + i * page, page, i * page, page,
                                prot, prot, 0, 0)
    state = [0] * 68
    state[64], state[65] = (start + page) & 0xFFFFFFFF, (start + page) >> 32
    commands += struct.pack("<4I68I", 5, 288, 6, 68, *state)
    head = struct.pack("<8I", 0xFEEDFACF, 0x0100000C, 0, 2, 4, len(commands), 0, 0)
    return (head + commands).ljust(page, b"\x1f") + b"\x2e" * 2 * page


@unittest.skipUnless((BOOT / "mkpayload.py").is_file(), "needs HakiOS common (HAKIOS)")
class Screen(unittest.TestCase):
    def test_both_screens(self):
        with tempfile.TemporaryDirectory() as td:
            work = Path(td)
            (work / "kernel").write_bytes(kernel())
            disk = bytearray(4 << 20)
            disk[32:36] = b"NXSB"
            (work / "stage").write_bytes(disk)
            os.utime(work / "stage", (int(time.time()) - 60,) * 2)
            (work / "seed").write_bytes(bytes(range(256)))
            (work / "target_profile.h").write_text(profile(target_blob()) + stage_epoch(work / "stage") +
                                                   lab_unit(work / "unit", create=True))
            subprocess.run([sys.executable, "-B", BOOT / "mkpayload.py", "-o", work / "payload",
                            f"kernel={work / 'kernel'}", f"ramdisk={work / 'stage'}", f"seed={work / 'seed'}"],
                           check=True, stdout=subprocess.DEVNULL)
            for native in (False, True):
                exe = work / f"test-{native}"
                flags = ["-DCORAL_DSU", "-DCORAL_PRIME", "-DCORAL_CORES=8", "-DCORAL_UFS", "-DCORAL_RAM_STARTUP",
                         "-DCORAL_ACTIVE_CLOCKS", "-DCORAL_QUEUE_TEST", "-DCORAL_BAR_LOG", "-DCORAL_NATIVE"]
                if native:
                    flags += ["-DCORAL_NATIVE_SCREEN", "-DCORAL_USB", "-DCORAL_HZ=60", "-DCORAL_CAMERA"]
                subprocess.run(["clang", *flags, "-std=gnu11", "-g", "-O1", "-Wall", "-Wextra", "-Werror",
                                "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-I", work,
                                "-I", BOOT / "src", "tests/payload.c", "loader/payload.c", "loader/adt.c",
                                "-o", exe], cwd=ROOT, check=True)
                text = subprocess.check_output([exe, work / "payload"], text=True)
                self.assertEqual("PASS iPhone 11 screen 828 x 1792 at 2" in text, not native)

    def test_failure_screen(self):
        common = BOOT.parents[2]
        with tempfile.TemporaryDirectory() as td:
            # The client includes this name. The test supplies its contents.
            (Path(td) / "iokit.c").write_text("")
            exe = Path(td) / "surface"
            subprocess.run(["clang", "-std=gnu11", "-g", "-O1", "-Wall", "-Wextra", "-Werror",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-I", td,
                            "-I", common / "tools/qemu-init", "-I", common / "include", "-DCORAL_DSU",
                            "-DCORAL_FULL_DISK", "-DCORAL_RAM_STARTUP", "tests/surface.c",
                            common / "tools/qemu-init/text.c", "-o", exe], cwd=ROOT, check=True)
            subprocess.run([exe], check=True)


if __name__ == "__main__":
    unittest.main()
