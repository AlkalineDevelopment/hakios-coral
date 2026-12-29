#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Audit a linked kernel built with CORAL_GPU=1. Reads the file only."""
from pathlib import Path
import re
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import gpu_firmware  # noqa: E402

SYMBOLS = ("_hakios_drivers_init", "_core_read", "_core_write", "_rd", "_wr")


def bodies(text):
    return re.findall(r"(?ms)^[\da-f]+ <(\w+)>:\n(.*?)(?=^[\da-f]+ <|\Z)", text)


def check_order(text):
    """The GPU test ends before the disk driver may register anything."""
    code = dict(bodies(text)).get("_hakios_drivers_init", "")
    calls = re.findall(r"\bbl\s+0x[\da-f]+ <(\w+)>", code)
    want = ("_coral_gpu_init", "_coral_ufs_init")
    if [c for c in calls if c in want] != list(want):
        raise ValueError(f"start order {calls}")


def check_access(text):
    """A hypervisor can only imitate a load or store with a plain base register."""
    seen = {"_rd": 0, "_wr": 0}
    for name, code in bodies(text):
        if name in seen:
            access = re.findall(r"\b(ldr|str|ldp|stp|ldur|stur)\s+([^\n]+)", code)
            word = access[0] if len(access) == 1 else ("", "")
            if not re.fullmatch(r"w\d+, \[x\d+\]", word[1].strip()) or word[0] != ("ldr" if name == "_rd" else "str"):
                raise ValueError(f"{name}: {access}")
            seen[name] += 1
    code = dict(bodies(text))
    for caller, callee in (("_core_read", "_rd"), ("_core_write", "_wr")):
        if f"<{callee}>" not in code.get(caller, "") or not seen[callee]:
            raise ValueError(f"{caller} does not use {callee}")


def check_contents(kernel, files):
    for name, data in files.items():
        if kernel.count(data) != 1:
            raise ValueError(f"{name} is not embedded once")
    for text in (b"CORAL GPU READY", b"HakiosMetalDevice\0", b"HakiosGPUUserClient\0"):
        if text not in kernel:
            raise ValueError(f"missing {text!r}")
    if b"adreno: THE GPU" in kernel:
        raise ValueError("the original GPU driver is still linked")


if __name__ == "__main__":
    path, firmware = Path(sys.argv[1]), Path(sys.argv[2])
    tool = ["xcrun"] if sys.platform == "darwin" else []
    listing = subprocess.check_output(tool + ["llvm-objdump", "-d", "--no-show-raw-insn",
                                      "--disassemble-symbols=" + ",".join(SYMBOLS), str(path)], text=True)
    check_order(listing)
    check_access(listing)
    check_contents(path.read_bytes(), gpu_firmware.load(firmware))
    print("PASS GPU start before the disks, plain register access, pinned firmware")
