#!/usr/bin/env python3
"""Probe the UFS peripheral on QEMU's virtual PCI device with an isolated test disk."""

import argparse
import re
import struct
import subprocess
import tempfile
import time
from pathlib import Path

import disk
from handoff import ARENA, ARENA_END, FB, FRAME, GUARD, KERNEL, Machine, symbol
from inputs import require, sha

IMAGE = Path("Image.audited")
SETUP = [(0x34, 1), (0x90, 0x16), (0x50, 0x70000000), (0x60, 1)]
REGS = [0x00, 0x08, 0x34, 0x30, 0x50, 0x54, 0x60, 0x58, 0x80, 0x78]
DENIED = ("disabled", "iommu", "dma_map", "timer")


def check_io(trace, opcodes):
    """Compare UPIUs to both the SCSI parser and the read-only block backend."""
    require("blk_co_pwritev" not in trace, "disk write")
    # QEMU can read 512 bytes at startup before enabling the HBA.
    before, sep, guest = trace.partition("ufs_mmio_write")
    require(sep and "scsi_req_parsed" not in before, "unexpected setup")
    preads = re.findall(r"blk_co_preadv .*?offset (\d+) bytes (\d+)", before)
    require(preads in ([], [("0", "512")]), "unknown startup reads")
    parsed, addresses, blocks = [], [], []
    lba = 0
    for op in opcodes:
        if op == 0x28:
            lba += 1
            blocks.append((lba * 4096, 4096))
        tag = 1 if not op else 2 + lba
        parsed.append((tag, op, int(op != 0), {0: 0, 0x25: 8, 0x28: 4096}[op]))
        addresses.append((tag, op, lba))

    def rows(pattern):
        return [tuple(map(int, x)) for x in re.findall(pattern, guest)]

    require(guest.count("scsi_req_parsed") == 2 * len(parsed), "unparsed SCSI")
    require(
        rows(
            r"scsi_req_parsed target 0 lun 0 tag (\d+) command (\d+) dir (\d+) length (\d+)"
        )
        == parsed,
        "SCSI transfer",
    )
    require(
        rows(r"scsi_req_parsed_lba target 0 lun 0 tag (\d+) command (\d+) lba (\d+)")
        == addresses,
        "SCSI LBA",
    )
    require(
        guest.count("blk_co_preadv") == len(blocks)
        and rows(r"blk_co_preadv .*?offset (\d+) bytes (\d+)") == blocks,
        "disk reads",
    )


def check_trace(work, scenario, kind, report):
    trace = (work / "trace").read_text()
    reads, writes = [], []
    for action, addr, data, size in re.findall(
        r"ufs_mmio_(read|write) addr (0x[\da-f]+) data (0x[\da-f]+) size (\d+)", trace
    ):
        require(size == "4", "MMIO width")
        if action == "read":
            reads.append(int(addr, 16))
        else:
            writes.append((int(addr, 16), int(data, 16)))
    require(len(reads) + len(writes) == trace.count("ufs_mmio_"), "unparsed MMIO")
    active = scenario != "flame" and scenario not in DENIED
    expected = SETUP.copy()
    opcodes = []
    if active and kind == "gpt":
        cmds = report[2]
        base = KERNEL + symbol(IMAGE, "area")
        expected += [(0x60, 0), (0x50, base), (0x54, 0), (0x60, 1)]
        expected += [(0x58, 1)] * cmds
        expected += [(0x60, 0), (0x50, 0x70000000), (0x54, 0), (0x60, 1)]
        count = (
            1
            if scenario in ("header", "wrong_lba")
            else 2
            if scenario == "short"
            else 5
        )
        retry = cmds - count - 2
        require(retry in (0, 1), "unexpected command count")
        opcodes = [0] * (1 + retry) + [0x25] + [0x28] * count
        require(
            reads[:20] == REGS * 2 and set(reads) == set(REGS), "status register set"
        )
    else:
        require(reads == (REGS * 2 if active else []), f"MMIO reads: {reads[:20]}")
    require(writes == expected, f"unexpected MMIO writes: {writes[:24]}")
    requests = re.findall(
        r"ufs_exec_scsi_cmd slot 0, lun 0x0, opcode 0x([\da-f]+)", trace
    )
    require([int(x, 16) for x in requests] == opcodes, f"commands {requests[:12]}")
    for event in ("ufs_process_req", "ufs_exec_", "ufs_complete_req"):
        require(trace.count(event) == len(opcodes), f"unexpected {event}")
    require("ufs_err_" not in trace, "UFS model error")
    check_io(trace, opcodes)
    print(
        f"PASS {scenario} | {len(reads)} reads, {len(writes) - len(SETUP)} probe MMIO writes, SCSI {opcodes}"
    )


def validate(report, scenario):
    print("GPT", *report)
    (
        code,
        step,
        _cmds,
        restored,
        last,
        block,
        hdr,
        table,
        used,
        matched,
        other,
        boot,
        sup,
        data,
    ) = report
    require(
        (restored, last, block) == (1, disk.LAST, disk.BLOCK),
        "capacity or list restore",
    )
    if scenario in ("header", "wrong_lba"):
        require(
            (code, step) == (18, 2) and not any(report[6:]),
            "invalid primary not rejected",
        )
    elif scenario == "entries":
        require(
            (code, step, hdr) == (20, 6, 1) and not any(report[7:]),
            "invalid table not rejected",
        )
    else:
        delta = int(scenario == "different")
        require(
            (code, step, hdr, table)
            == (21 * delta, 3 if scenario == "short" else 6, 1, 1),
            "unexpected GPT result",
        )
        require((used, matched, other) == (15, 15 - delta, delta), "partition match")
        require(
            (boot, sup, data) == (16384, 2381824, 28727291 - delta), "incorrect sizes"
        )
    return code


def run(scenario, quick, kind):
    with tempfile.TemporaryDirectory() as temp:
        wd = Path(temp)
        report = None
        if kind == "gpt":
            disk.fixture(wd / "fixture.raw", scenario)
        else:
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
        elif scenario in ("iommu", "dma_map", "timer"):
            prop = {
                "iommu": ["/soc/ufshc@1d84000", "iommus", "1"],
                "dma_map": ["/soc", "dma-ranges", "0", "0", "0", "4096"],
                "timer": ["/soc/timer", "interrupts", "1", "11", "3848"],
            }[scenario]
            subprocess.run(["fdtput", "-ti", dtb, *prop], check=True)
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
                if scenario not in DENIED:
                    if scenario == "ok":
                        Path("frame.bgra").write_bytes(frame)
                    color = "b8e657ff"
                    if kind == "gpt":
                        addr = KERNEL + symbol(IMAGE, "media_report")
                        report = struct.unpack("<14I", m.read(addr, 56))
                        if validate(report, scenario):
                            color = "61adffff"
                    require(
                        values[1:8] == (0x400, 1, 15, 0x70000000, 0, 1, 0),
                        "controller registers",
                    )
                    require(values[-3:] == (1, 1, 1), "missing ready result")
                    require(
                        frame[:4] == frame[-4:] == bytes.fromhex(color),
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
        check_trace(wd, scenario, kind, report)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("kind", choices=("registers", "gpt"))
    parser.add_argument("--quick", action="store_true")
    args = parser.parse_args()
    print("Image SHA-256", sha(IMAGE.read_bytes()))
    more = (
        (
            "iommu",
            "dma_map",
            "timer",
            "header",
            "wrong_lba",
            "entries",
            "different",
            "short",
        )
        if args.kind == "gpt"
        else ()
    )
    for case in ("flame", "disabled", "ok", *more):
        run(case, args.quick, args.kind)
