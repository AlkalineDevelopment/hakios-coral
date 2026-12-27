#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""QEMU-only fault test. Leave the first block absent in a temporary RAM index."""

import os
import shutil
import struct
import sys
import tempfile
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from handoff import Machine
from inputs import GOOGLE, LAB, require
from ios_sparse import BLOCK, HEADER, MAGIC
from pack_ramdisk import pack


def missing_root_index(image):
    data = bytearray(image)
    pos = data.rfind(MAGIC)
    require(pos >= 0, "sparse header missing")
    _, block_size, total, count, index, body = HEADER.unpack_from(data, pos)
    require(
        block_size == BLOCK and index == BLOCK and body == BLOCK + total * 4, "geometry"
    )
    require(
        0 < count < total and pos + body + count * BLOCK <= len(data), "table bounds"
    )
    require(struct.unpack_from("<I", data, pos + index)[0] == 1, "first block absent")
    struct.pack_into("<I", data, pos + index, 0)
    return data


def run():
    root = LAB / "artifacts/vsystem"
    with tempfile.TemporaryDirectory() as tmp:
        wd = Path(tmp)
        image = wd / "Image"
        data = (root / "Image").read_bytes()
        raw = (LAB / "artifacts/coral-system.img").read_bytes()
        damaged = missing_root_index(raw)
        if raw not in data:
            raw, damaged = pack(raw), pack(damaged)
        require(len(raw) == len(damaged) and data.count(raw) == 1, "RAM disk mismatch")
        image.write_bytes(data.replace(raw, damaged, 1))
        shutil.copyfile(root / "symbols.txt", wd / "symbols.txt")
        log = wd / "serial.log"
        m = Machine(wd, image, GOOGLE / "coral10-fixture.dtb", log, xnu=True, cpus=8)
        try:
            m.cmd("cont")
            deadline = time.monotonic() + 40
            while m.p.poll() is None and time.monotonic() < deadline:
                if log.exists() and "CORAL HOLD seconds=6" in log.read_text(
                    errors="replace"
                ):
                    break
                time.sleep(0.1)
            start = time.monotonic()
            require(m.p.wait(timeout=12) == 0, "failure did not reset")
            elapsed = time.monotonic() - start
            tail = log.read_text(errors="replace")
            for msg in (
                "coral: missing APFS block 0",
                "CORAL STAGE ERROR /flash",
                "CORAL HOLD seconds=6",
                "CORAL VOLUMES FAILED",
                "CORAL RESET REQUEST",
            ):
                require(msg in tail, f"not found: {msg}\n{tail[-600:]}")
            for msg in ("CORAL VOLUMES PASS", "CORAL STAGE exec", "panic("):
                require(msg not in tail, f"unexpected: {msg}")
            require(4 <= elapsed <= 11, "unexpected restart delay")
            print(
                f"PASS: missing root block rejected, error panel, reset in {elapsed:.1f}s"
            )
        finally:
            m.close()


if __name__ == "__main__":
    os.umask(0o077)
    run()
