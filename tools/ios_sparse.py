#!/usr/bin/env python3
"""Make a private RAM disk from read-only QEMU traces and three APFS images."""

import argparse
import os
import re
import struct
import tempfile
from contextlib import ExitStack
from pathlib import Path

BLOCK = 4096
SECTORS = BLOCK // 512
STAGE = 4 << 20
MAGIC = b"HAKIOSSPARSE1".ljust(16, b"\0")
HEADER = struct.Struct("<16sIQQQQ")
READ = re.compile(
    r"virtio_blk_handle_read vdev (0x[0-9a-f]+) req 0x[0-9a-f]+ sector (\d+) nsectors (\d+)"
)


def containers(source):
    """Require exactly three self-sized, contiguous APFS containers."""
    size = source.seek(0, os.SEEK_END)
    starts = []
    offset = 0
    for _ in range(3):
        source.seek(offset)
        header = source.read(48)
        if len(header) < 48:
            raise ValueError("Truncated APFS header")
        magic, unit, count = struct.unpack_from("<4sIQ", header, 32)
        if magic != b"NXSB" or unit != BLOCK or count < 1:
            raise ValueError("Invalid APFS geometry")
        starts.append(offset // BLOCK)
        offset += count * BLOCK
    if offset != size or size > (32 << 30):
        raise ValueError("Unexpected container bounds")
    return starts, size // BLOCK


def trace_blocks(lines, starts, total):
    """Recognize the system disk by reads of all three superblocks, never a host pointer."""
    devices = {}
    for line in lines:
        match = READ.fullmatch(line.strip())
        if not match:
            raise ValueError("Unknown trace event or attempted write")
        dev, offset, count = match.groups()
        start = int(offset)
        end = start + int(count)
        if start >= end or end > total * SECTORS or end - start > 65536:
            raise ValueError("Invalid sector range")
        devices.setdefault(dev, set()).update(
            range(start // SECTORS, (end + SECTORS - 1) // SECTORS)
        )
    disks = [blocks for blocks in devices.values() if blocks.issuperset(starts)]
    if len(disks) != 1:
        raise ValueError("Trace must identify one complete three-container disk")
    return disks[0]


def layout(total, ordered):
    table = bytearray(BLOCK + 4 * total)
    HEADER.pack_into(table, 0, MAGIC, BLOCK, total, len(ordered), BLOCK, len(table))
    for slot, block in enumerate(ordered, 1):
        if not 0 <= block < total:
            raise ValueError("Block outside system disk")
        struct.pack_into("<I", table, BLOCK + 4 * block, slot)
    return table


def block_at(source, block):
    source.seek(block * BLOCK)
    data = source.read(BLOCK)
    if len(data) != BLOCK:
        raise ValueError("Truncated input block")
    return data


def neighbors(blocks, total, radius):
    """Cover both ends of each observed run without crossing disk boundaries."""
    if not 0 <= radius <= 64:
        raise ValueError("Expected a margin of zero to 64 blocks")
    covered = set(blocks)
    for block in blocks:
        if not 0 <= block < total:
            raise ValueError("Block outside system disk")
        if block-1 not in blocks:
            covered.update(range(max(0, block-radius), block))
        if block+1 not in blocks:
            covered.update(range(block+1, min(total, block+radius+1)))
    return covered


def assemble(disk, traces, stage, output, *, extra=(), resident=False, margin=0, packed=False,
             high_compression=False, base=None):
    packed = packed or high_compression
    if packed and not resident:
        raise ValueError("Packed blocks require a resident disk")
    if base is not None and not packed:
        raise ValueError("A packed base requires a packed output")
    if output.resolve() in {f.resolve() for f in [disk, stage, base, *traces] if f is not None}:
        raise ValueError("Output aliases an input")
    if stage.stat().st_size != STAGE:
        raise ValueError("Expected 4 MiB stage")
    first = stage.read_bytes()
    if struct.unpack_from("<4sIQ", first, 32) != (b"NXSB", BLOCK, STAGE // BLOCK):
        raise ValueError("Invalid stage geometry")
    with disk.open("rb") as source, ExitStack() as inputs:
        starts, total = containers(source)
        blocks = set()
        for trace in traces:
            with trace.open("r", encoding="ascii") as events:
                blocks.update(trace_blocks(events, starts, total))
        if margin:
            blocks = neighbors(blocks, total, margin)
        blocks.update(extra)
        previous = None
        if base is not None:
            from packed_blocks import PackedBase
            previous = PackedBase(inputs.enter_context(base.open("rb")), STAGE, total)
            blocks.update(i for i, slot in enumerate(previous.slots) if slot)
        budget = 256 << 20
        if resident:
            from resident import MAXIMUM
            budget = MAXIMUM - STAGE - BLOCK - 4 * total
        if not traces or (not packed and len(blocks) > budget // BLOCK):
            raise ValueError("Missing trace or RAM budget exceeded")
        ordered = sorted(blocks)
        with tempfile.NamedTemporaryFile(dir=output.parent, delete=False) as tmp:
            path = Path(tmp.name)
        try:
            with path.open("wb") as image:
                image.write(first)
                if packed:
                    from packed_blocks import check_records, write_records
                    table, size = write_records(image, source, total, ordered, budget,
                                                high_compression=high_compression, base=previous)
                else:
                    table = layout(total, ordered)
                    image.write(table)
                    for block in ordered:
                        image.write(block_at(source, block))
                padding = bytes(-image.tell() % 16384)
                image.write(padding)
            with path.open("rb") as image:
                if image.read(STAGE) != first:
                    raise ValueError("RAM disk stage mismatch")
                if packed:
                    check_records(image, source, table, ordered, size)
                else:
                    if image.read(len(table)) != table:
                        raise ValueError("RAM disk metadata mismatch")
                    for block in ordered:
                        if image.read(BLOCK) != block_at(source, block):
                            raise ValueError(f"Block {block} differs from input")
                if image.read() != padding:
                    raise ValueError("Incorrect end of RAM disk")
            path.replace(output)
        finally:
            path.unlink(missing_ok=True)
    print(
        f"Checked {len(ordered)} of {total} blocks, {output.stat().st_size} bytes in RAM"
    )
    return len(ordered)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("disk", type=Path)
    parser.add_argument("stage", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("traces", type=Path, nargs="+")
    parser.add_argument("--include-block", action="append", type=int, default=[])
    parser.add_argument("--margin", type=int, default=0, help="neighboring blocks per side of a trace run")
    parser.add_argument("--include-range", nargs=2, type=int, action="append", default=[],
                        metavar=("FIRST", "COUNT"), help="additional range of source blocks")
    parser.add_argument("--resident", action="store_true", help="use the larger RAM relay budget")
    parser.add_argument("--base", type=Path, help="retain all records of a previous packed disk and verify them against the source")
    compression = parser.add_mutually_exclusive_group()
    compression.add_argument("--lz4", action="store_true", help="pack resident blocks independently for XNU")
    compression.add_argument("--lz4-hc", action="store_true",
                             help="spend more host time compressing the same raw LZ4 block format")
    args = parser.parse_args()
    for start, count in args.include_range:
        if start < 0 or not 1 <= count <= 65536:
            parser.error("invalid extra range")
        args.include_block.extend(range(start, start+count))
    assemble(args.disk, args.traces, args.stage, args.output, extra=args.include_block,
             resident=args.resident, margin=args.margin, packed=args.lz4, high_compression=args.lz4_hc,
             base=args.base)
