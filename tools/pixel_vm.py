#!/usr/bin/env python3
"""Run the exact post-decompression candidate with a Coral-addressed QEMU GIC and SMC."""

import argparse
import os
import tempfile
import time
from pathlib import Path

from boot_xnu import screenshot
from handoff import FB, FRAME, Machine
from inputs import require, sha


def run(image, tree, expected, output, quick):
    print(f"Testing {image} sha256={sha(image.read_bytes())}", flush=True)
    with tempfile.TemporaryDirectory() as tmp:
        m = Machine(Path(tmp), image, tree, pixel=True)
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
                raise RuntimeError(f"expected frame never appeared, last PC {m.registers()[:150]}")
            frame = screenshot(m, output.with_suffix(".png"))
            output.write_bytes(frame)
            require(sha(frame) == expected, "panel changed during capture")
            print(
                "PASS: the phone Image produced the same frame as the serial-checked kernel", flush=True
            )
            if not quick:
                result = m.p.wait(timeout=85)
                elapsed = time.monotonic() - started
                require(result == 0 and 40 <= elapsed <= 120, "unexpected termination")
                print(f"PASS: QEMU exited on simulated SMC reset ({elapsed:.1f}s)", flush=True)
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
