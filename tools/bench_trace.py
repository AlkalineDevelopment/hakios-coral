#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Prepare a bounded local read workload for the Pixel, without disk contents."""
import argparse
import hashlib
import os
from pathlib import Path

from cache_replay import BLOCK, CHUNK, PAGES, containers, replay, workload


def prepare(root, trace, header):
    with (root / "test/system.apfs").open("rb") as source, trace.open() as stream:
        starts, total = containers(source)
        if tuple(b - a for a, b in zip(starts, starts[1:] + [total])) != PAGES:
            raise ValueError("Expected a 24B156 system disk")
        reads = workload(stream, starts, total)
        if not 1 <= len(reads) <= 300000:
            raise ValueError("Unexpected workload length")
        direct = replay(reads, 64, 1)[0]
        large = replay(reads, 16384, 8)[0]
        if direct[2] < 16384 or max(direct[3], large[3]) > 30000:
            raise ValueError("Workload must exercise a GiB within the diagnostic budget")
        digest, pages = hashlib.sha256(), []
        for start, end in reads:
            if start % BLOCK or end - start != BLOCK:
                raise ValueError("Only aligned single-page reads are supported")
            pages.append(start // BLOCK)
            source.seek(start)
            data = source.read(BLOCK)
            if len(data) != BLOCK:
                raise ValueError("Short reference read")
            digest.update(data)
    with header.open("x") as out:
        print("static const uint32_t bench_pages[]={", file=out)
        for i in range(0, len(pages), 16):
            print(",".join(map(str, pages[i:i + 16])) + ",", file=out)
        print("};", file=out)
        print("static const uint8_t bench_expected[]={"+",".join(map(str, digest.digest()))+"};", file=out)
        print(f"enum {{ BENCH_SMALL={direct[3]}, BENCH_BIG={large[3]} }};", file=out)
    print(f"Private replay: {len(pages)} pages, {direct[2]} distinct {CHUNK}-byte groups, "
          f"{direct[3]}/{large[3]} expected fills")


if __name__ == "__main__":
    os.umask(0o077)
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("root", "trace", "header"):
        parser.add_argument(arg, type=Path)
    args = parser.parse_args()
    prepare(args.root, args.trace, args.header)
