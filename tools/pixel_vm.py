#!/usr/bin/env python3
"""Run the exact post-decompression candidate with a Coral-addressed QEMU GIC and SMC."""

import argparse
import os
import subprocess
import tempfile
import time
from pathlib import Path

from boot_xnu import screenshot
from handoff import FB, FRAME, GUARD, KERNEL, Machine, symbol
from inputs import require, sha


def verify_conflict(image, tree, where):
    """A single reserved page inside the proposed expansion must prevent handoff."""
    with tempfile.TemporaryDirectory() as tmp:
        wd = Path(tmp)
        dtb = wd / "conflict.dtb"
        dtb.write_bytes(tree.read_bytes())
        base = symbol(image, "xnu_window_base")
        end = base + (symbol(image, "xnu_window_mib") << 20)
        conflict = {"first": base, "DMA": 0xAC800000, "final": end - 4096}[where]
        subprocess.run(
            [
                "fdtput",
                "-tx",
                dtb,
                "/reserved-memory/hyp_mem",
                "reg",
                f"{conflict >> 32:x}",
                f"{conflict & 0xffffffff:x}",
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
            for addr in (m.arena_start - GUARD, m.arena_start, m.arena_end):
                require(m.read(addr, GUARD) == b"\xa5" * GUARD, "memory guard")
            require(not any(m.read(m.arena_end - GUARD, GUARD)), "reservation modified")
            print(
                f"PASS: a reservation in the {where} page prevents XNU handoff", flush=True
            )
        finally:
            m.close()


MINT = bytes.fromhex("b8e657ff")
MUTED = bytes.fromhex("cbb99fff")
AMBER = bytes.fromhex("61adffff")
WHITE = bytes.fromhex("f8f6f3ff")
DIGITS = (
    (62, 81, 73, 69, 62),
    (0, 66, 127, 64, 0),
    (98, 81, 73, 73, 70),
    (34, 65, 73, 73, 54),
    (24, 20, 18, 127, 16),
    (39, 69, 69, 69, 57),
    (62, 73, 73, 73, 50),
    (1, 113, 9, 5, 3),
    (54, 73, 73, 73, 54),
    (38, 73, 73, 73, 62),
)


def sample(frame, x, y):
    offset = (y * 1440 + x) * 4
    return frame[offset : offset + 4]


def metric(frame, y):
    value = 0
    for i in range(6):
        glyph = tuple(
            sum(
                (sample(frame, 966 + i * 72 + 12 * x, y + 6 + 12 * j) == WHITE) << j
                for j in range(7)
            )
            for x in range(5)
        )
        if not any(glyph):
            return value if i else None
        if glyph not in DIGITS:
            return None
        value = value * 10 + DIGITS.index(glyph)
    return value


def check_buttons(m, output, mode):
    deadline = time.monotonic() + 27
    marker = {"keys": MINT, "idle": MUTED, "denied": AMBER}[mode]
    expected_events = 6 if mode == "keys" else 0
    while time.monotonic() < deadline:
        time.sleep(0.3)
        active = m.read(FB + (1654 * 1440 + 115) * 4, 4)
        if active == AMBER and mode != "denied":
            time.sleep(0.15)
            frame = m.read(FB, FRAME)
            output.write_bytes(frame)
            raise RuntimeError(
                f"input or bus failed at {metric(frame, 2130)} reads, queue code {metric(frame, 2580)}"
            )
        if active != marker:
            continue
        m.cmd("stop")
        try:
            frame = m.read(FB, FRAME)
            if any(sample(frame, 115, y) != marker for y in (1270, 1462, 1654)):
                continue
            stage, reads, events = (metric(frame, y) for y in (1970, 2130, 2290))
            if events != expected_events or reads is None:
                continue
            if mode == "denied":
                require(
                    stage == 4 and not reads and frame[:4] == AMBER, "false readiness"
                )
            else:
                require(
                    stage == 5 and reads > 6 and frame[:4] == MINT, "incomplete probe"
                )
            for address in (FB - GUARD, FB + FRAME, m.arena_start - GUARD, m.arena_end):
                require(
                    m.read(address, GUARD) == b"\xa5" * GUARD,
                    "button test crossed guard",
                )
            output.write_bytes(frame)
            print(
                f"PASS: simulated {mode}, stage {stage}, {reads} good reads, {events} queue events",
                flush=True,
            )
            return
        finally:
            m.cmd("cont")
    output.write_bytes(m.read(FB, FRAME))
    raise RuntimeError(f"missing button result for {mode}")


# Error, RPMh/SPI transaction trace, acknowledgements, ready flag, packets.
CHIP = {
    "ftm5": (0, "DARI", 2, 1, 3),
    "slot1": (0, "DARI", 2, 1, 3),
    "conflict": (41, "", 0, 0, 0),
    "stale": (49, "D", 0, 0, 0),
    "stall": (65, "DAX", 2, 0, 0),
    "fault": (70, "DAR", 2, 0, 2),
    "silent": (71, "DA", 2, 0, 200),
    "other": (73, "DARI", 2, 1, 3),
}

CONTACT = {
    "swipe": ("DARISdudmmmmmmu", 1, 1, 6, 2, 10),
    "tap": ("DARISdu", 1, 0, 0, 1, 2),
    "quiet": ("DARIS", 0, 0, 0, 0, 0),
}

ENGINE = {
    "lost": (7, 82),
    **{mode: (5, row[0]) for mode, row in CHIP.items()},
    "se4": (4, 0),
    "foreign": (2, 4),
    "mux": (2, 6),
    "halted": (3, 26),
    "wrong": (4, 30),
    "busy": (4, 32),
}


def check_engine(m, output, mode):
    deadline = time.monotonic() + 21
    while time.monotonic() < deadline:
        if m.read(FB + (720 * 1440 + 121) * 4, 4) in (AMBER, MINT):
            time.sleep(0.3)
            break
        time.sleep(0.25)
    m.cmd("stop")
    try:
        frame = m.read(FB, FRAME)
        output.write_bytes(frame)
        stage, error = metric(frame, 980), metric(frame, 1140)
        trace = Path("clock.trace")
        clocks = trace.read_text() if trace.exists() else ""
        expected = ENGINE[mode]
        require(
            (stage, error) == expected,
            f"{mode} stage {stage}, error {error}, clock {clocks!r}",
        )
        require(
            frame[:4] == frame[-4:] == (MINT if not error else AMBER),
            "wrong result band",
        )
        require(clocks == ("+-" if stage >= 3 else ""), "SE4 clock lifetime")
        if mode == "lost":
            require(Path("chip.trace").read_text() == "DARISE", "no error shutdown")
        if mode in CHIP:
            trace = Path("chip.trace")
            events = trace.read_text() if trace.exists() else ""
            data = (error, events, *(metric(frame, y) for y in (1420, 1580, 2060)))
            require(data == CHIP[mode], f"unexpected chip transactions or metrics {data}")
        for address in (FB - GUARD, FB + FRAME, m.arena_start - GUARD, m.arena_end):
            require(
                m.read(address, GUARD) == b"\xa5" * GUARD, "engine test crossed guard"
            )
        print(
            f"PASS: simulated {mode}, stage {stage}, error {error}, SE4 {clocks or 'untouched'}",
            flush=True,
        )
    finally:
        m.cmd("cont")


def check_contacts(m, output, mode):
    trace, *totals = CONTACT[mode]
    deadline = time.monotonic() + 28
    values = []
    while time.monotonic() < deadline:
        time.sleep(0.4)
        events = Path("chip.trace")
        if not events.exists() or events.read_text() != trace:
            continue
        m.cmd("stop")
        try:
            frame = m.read(FB, FRAME)
            values = [metric(frame, 2000 + 130 * i) for i in range(5)]
            if values != totals:
                continue
            output.write_bytes(frame)
            accent = MINT if mode == "swipe" else bytes.fromhex("ffd654ff")
            require(sample(frame, 125, 620) == accent, "wrong contact state")
            require(Path("clock.trace").read_text() == "+", "lost SE4 during scan")
            if mode != "quiet":
                require(sample(frame, 320, 1050) == WHITE, "missing tap marker")
            if mode == "swipe":
                require(sample(frame, 1090, 955) == WHITE, "wrong release location")
                require(sample(frame, 655, 1500) == bytes.fromhex("68afffff"), "wrong stroke")
            for address in (FB - GUARD, FB + FRAME, m.arena_start - GUARD, m.arena_end):
                require(m.read(address, GUARD) == b"\xa5" * GUARD, "contact guard")
            print(f"PASS: {mode} SPI to queue to IOSurface, metrics {values}", flush=True)
            return
        finally:
            m.cmd("cont")
    output.write_bytes(m.read(FB, FRAME))
    raise RuntimeError(f"missing {mode} contact result {values}")


SMP = {"smp2": 2, "smp4": 4, "smp8": 8, "prime": 8, "system": 8}


def check_absent_cpu(image, tree, cpus):
    # A complete FDT but no secondary CPUs in the firmware.
    with tempfile.TemporaryDirectory() as tmp:
        m = Machine(Path(tmp), image, tree, pixel=True, xnu=True)
        try:
            m.cmd("cont")
            require(m.p.wait(timeout=12) == 0, "missing cores did not request reset")
            print(f"PASS: firmware missing CPUs for {cpus}-core boot, reset", flush=True)
        finally:
            m.close()


def run(image, tree, expected, output, quick, fixture, load=False, vmstat=False, resident=None):
    cpus = SMP.get(fixture, 1)
    if fixture in SMP:
        os.environ["CORAL_TEST_AFF1"] = "1"
        check_absent_cpu(image, tree, cpus)
    elif fixture in ENGINE or fixture in CONTACT:
        os.environ["CORAL_TEST_TOUCH"] = fixture
        os.environ["CORAL_TEST_PMIC"] = "idle"
    elif fixture != "none":
        os.environ["CORAL_TEST_PMIC"] = fixture
    print(f"Testing {image} sha256={sha(image.read_bytes())}", flush=True)
    for where in ("first", "DMA", "final"):
        verify_conflict(image, tree, where)
    if resident is not None:
        with tempfile.TemporaryDirectory() as tmp:
            m = Machine(Path(tmp), image, tree, pixel=True, xnu=True, cpus=cpus)
            try:
                m.cmd("cont")
                require(m.p.wait(timeout=12) == 0, "missing resident disk did not reset")
                print("PASS: absent resident disk requested reset", flush=True)
            finally:
                m.close()
    with tempfile.TemporaryDirectory() as tmp:
        m = Machine(Path(tmp), image, tree, pixel=True, xnu=True, cpus=cpus, resident=resident)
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
            if load:
                rows = (1200, 1350, 1500, 1650, 1800, 2040, 2190, 2340, 2490)
                values = tuple(metric(frame, y) for y in rows)
                boot = 7 if fixture == "prime" else 0
                require(values == (8, 255, 131072, 0, 0, boot, 8, 255, m.mib - 1),
                        f"unexpected load result {values}")
                print(f"PASS: Aff1 eight-worker load {values}", flush=True)
            elif fixture == "system":
                rows = (815, 1200, 1350, 1500, 1650, 1800, 2040, 2190, 2340, 2490)
                values = tuple(metric(frame, y) for y in rows)
                if vmstat:
                    require(values == (63, 3, 16, 16, 7, 0, 2, 0, 16384, 3),
                            f"unexpected vm_stat result {values}")
                    print(f"PASS: vm_stat child 2, status 0, 16 KiB pages, three fields {values}", flush=True)
                else:
                    require(values == (63, 3, 15, 15, 7, 0, 7, 255, 0, 0),
                            f"unexpected read-only APFS result {values}")
                    print(f"PASS: three read-only mounts, 15 file comparisons, ISAR1 {values}", flush=True)
            elif fixture in SMP:
                values = tuple(metric(frame, y) for y in (1690, 1840, 1990, 2140, 2290, 2440))
                require(values == (cpus, cpus, (1 << cpus) - 1, m.mib - 1, 2, 0),
                        f"unexpected scheduler, memory or child metrics {values}")
                print(f"PASS: Aff1 scheduler and APFS {values}", flush=True)
            elif fixture in CONTACT:
                check_contacts(m, output, fixture)
            elif fixture in ENGINE:
                check_engine(m, output, fixture)
            elif fixture != "none":
                check_buttons(m, output, fixture)
            if not quick:
                result = m.p.wait(timeout=115)
                elapsed = time.monotonic() - started
                minimum = 70 if fixture in CONTACT else 40
                if fixture == "system":
                    hold = int(os.environ.get("CORAL_HOLD", "45"))
                    require(hold in (25, 45), "invalid expected display time")
                    minimum = hold - 1
                    require(elapsed < hold + 17, "late system profile restart")
                require(result == 0 and minimum <= elapsed <= 150, "unexpected termination")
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
    parser.add_argument(
        "--fixture", choices=("keys", "idle", "denied", "none", *ENGINE, *CONTACT, *SMP), default="none"
    )
    parser.add_argument("--load", action="store_true")
    parser.add_argument("--vmstat", action="store_true")
    parser.add_argument("--resident", type=Path)
    args = parser.parse_args()
    if (args.vmstat or args.resident) and args.fixture != "system":
        parser.error("--vmstat and --resident require the system fixture")
    if args.load and args.fixture not in ("smp8", "prime"):
        parser.error("--load requires smp8 or prime")
    run(args.image, args.tree, args.expected, args.output, args.quick, args.fixture, args.load,
        args.vmstat, args.resident)
