#!/usr/bin/env python3
"""Probe the UFS peripheral on QEMU's virtual PCI device with an isolated test disk."""

import argparse
import re
import struct
import subprocess
import tempfile
import time
from pathlib import Path

from handoff import ARENA, ARENA_END, FB, FRAME, GUARD, KERNEL, Machine, symbol
from inputs import require, sha

IMAGE = Path("Image.audited")
SETUP = [(0x34, 1), (0x90, 0x16), (0x50, 0x70000000), (0x60, 1)]
REGS = [0x00, 0x08, 0x34, 0x30, 0x50, 0x54, 0x60, 0x58, 0x80, 0x78]


def check_trace(work, scenario):
    trace = (work / "trace").read_text()
    reads, writes = [], []
    for kind, addr, data, size in re.findall(
        r"ufs_mmio_(read|write) addr (0x[\da-f]+) data (0x[\da-f]+) size (\d+)", trace
    ):
        require(size == "4", "MMIO width")
        if kind == "read":
            reads.append(int(addr, 16))
        else:
            writes.append((int(addr, 16), int(data, 16)))
    require(
        writes == SETUP,
        f"unexpected MMIO writes, including fixture initialization: {writes}",
    )
    require(reads == (REGS * 2 if scenario == "ok" else []), f"MMIO reads: {reads}")
    require(
        "ufs_process_req" not in trace and "ufs_exec_" not in trace,
        "unexpected UFS request",
    )
    print(
        f"PASS {scenario} | {len(reads)} MMIO reads, zero probe writes and zero commands"
    )


def run(scenario, quick):
    with tempfile.TemporaryDirectory() as temp:
        wd = Path(temp)
        with (wd / "fixture.raw").open("xb") as f:
            f.truncate(16 << 20)
        dtb = wd / "tree.dtb"
        src = "flame11" if scenario == "flame" else "coral10"
        dtb.write_bytes(Path(src + "-fixture.dtb").read_bytes())
        if scenario == "disabled":
            subprocess.run(
                ["fdtput", "-ts", dtb, "/soc/ufshc@1d84000", "status", "disabled"],
                check=True,
            )
        m = Machine(wd, IMAGE, dtb, pixel=True, ufs=True)
        try:
            start = time.monotonic()
            m.cmd("cont")
            if scenario == "flame":
                target = KERNEL + symbol(IMAGE, "stop")
                time.sleep(0.7)
                require(
                    any(
                        f"PC={pc:016x}" in m.registers() for pc in (target, target + 4)
                    ),
                    "expected parked CPU",
                )
                require(not any(m.read(FB, FRAME)), "wrong phone modified viewport")
            else:
                ev = KERNEL + symbol(IMAGE, "evidence")
                while not any(m.read(ev + 48, 4)):
                    require(
                        time.monotonic() - start < 9,
                        "no controller snapshot: " + m.registers()[:130],
                    )
                    time.sleep(0.05)
                values = struct.unpack("<13I", m.read(ev, 52))
                print(scenario, *(f"{v:08x}" for v in values))
                frame = m.read(FB, FRAME)
                if scenario == "ok":
                    Path("frame.bgra").write_bytes(frame)
                    require(
                        values[1:8] == (0x400, 1, 15, 0x70000000, 0, 1, 0),
                        "controller registers",
                    )
                    require(values[-3:] == (1, 1, 1), "missing ready result")
                    require(
                        frame[:4] == frame[-4:] == bytes.fromhex("b8e657ff"),
                        "frame color",
                    )
                else:
                    require(values == (0,) * 12 + (1,), "invalid tree touched UFS")
            for address in (FB - GUARD, FB + FRAME, ARENA - GUARD, ARENA, ARENA_END):
                require(
                    m.read(address, GUARD) == bytes([0xA5]) * GUARD, "RAM guard changed"
                )
            if scenario == "ok" and not quick:
                require(m.p.wait(timeout=55) == 0, "QEMU reset")
                elapsed = time.monotonic() - start
                require(29 <= elapsed <= 55, "unexpected reset timing")
                print(f"Reset after {elapsed:.1f}s")
        except BaseException:
            if (wd / "trace").exists():
                print((wd / "trace").read_text()[-1100:])
            raise
        finally:
            m.close()
        check_trace(wd, scenario)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("kind", choices=("registers",))
    parser.add_argument("--quick", action="store_true")
    args = parser.parse_args()
    print("Image SHA-256", sha(IMAGE.read_bytes()))
    for case in ("flame", "disabled", "ok"):
        run(case, args.quick)
