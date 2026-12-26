#!/usr/bin/env python3
"""Run the exact post-decompression candidate with a Coral-addressed QEMU GIC and SMC."""

import argparse
import os
import subprocess
import tempfile
import time
from pathlib import Path

from boot_xnu import screenshot
from handoff import ARENA, FB, FRAME, GUARD, KERNEL, Machine, symbol
from inputs import require, sha


def verify_conflict(image, tree):
    """A single reserved page inside the proposed expansion must prevent handoff."""
    with tempfile.TemporaryDirectory() as tmp:
        wd = Path(tmp)
        dtb = wd / "conflict.dtb"
        dtb.write_bytes(tree.read_bytes())
        end = symbol(image, "xnu_window_mib") << 20
        subprocess.run(
            [
                "fdtput",
                "-tx",
                dtb,
                "/reserved-memory/hyp_mem",
                "reg",
                "1",
                f"{end - 4096:x}",
                "0",
                "1000",
            ],
            check=True,
        )
        m = Machine(wd, image, dtb, pixel=True, xnu=True)
        try:
            park = KERNEL + symbol(image, "stop")
            m.cmd("cont")
            deadline = time.monotonic() + 8
            while True:
                regs = m.registers()
                if any(f"PC={pc:016x}" in regs for pc in (park, park + 4)):
                    break
                require(time.monotonic() < deadline, "overlap failed to block handoff")
                time.sleep(0.1)
            require(not any(m.read(FB, FRAME)), "unexpected marker")
            for addr in (ARENA - GUARD, ARENA, m.arena_end):
                require(m.read(addr, GUARD) == b"\xa5" * GUARD, "memory guard")
            require(not any(m.read(m.arena_end - GUARD, GUARD)), "reservation modified")
            print(
                "PASS: a reservation in the final page prevents XNU handoff", flush=True
            )
        finally:
            m.close()


def run(image, tree, expected, output, quick):
    print(f"Testing {image} sha256={sha(image.read_bytes())}", flush=True)
    verify_conflict(image, tree)
    with tempfile.TemporaryDirectory() as tmp:
        m = Machine(Path(tmp), image, tree, pixel=True, xnu=True)
        try:
            m.cmd("cont")
            started = time.monotonic()
            deadline = started + 40
            while time.monotonic() < deadline:
                # Last line of the user program's green title band, well after the loader band.
                if m.read(FB + (1095 * 1440 + 112) * 4, 4) == bytes.fromhex("b8e657ff"):
                    time.sleep(0.5)
                    if sha(m.read(FB, FRAME)) == expected:
                        break
                time.sleep(0.25)
            else:
                output.write_bytes(m.read(FB, FRAME))
                raise RuntimeError(
                    f"expected frame never appeared, last PC {m.registers()[:150]}"
                )
            frame = screenshot(m, output.with_suffix(".png"))
            output.write_bytes(frame)
            require(sha(frame) == expected, "panel changed during capture")
            print(
                "PASS: the phone Image produced the same frame as the serial-checked kernel",
                flush=True,
            )
            if not quick:
                result = m.p.wait(timeout=85)
                elapsed = time.monotonic() - started
                require(result == 0 and 40 <= elapsed <= 120, "unexpected termination")
                print(
                    f"PASS: QEMU exited on simulated SMC reset ({elapsed:.1f}s)",
                    flush=True,
                )
        finally:
            m.close()


if __name__ == "__main__":
    os.umask(0o077)
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("tree", type=Path)
    parser.add_argument("expected")
    parser.add_argument("output", type=Path)
    parser.add_argument("--quick", action="store_true")
    args = parser.parse_args()
    run(args.image, args.tree, args.expected, args.output, args.quick)
