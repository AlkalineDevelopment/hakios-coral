#!/usr/bin/env python3
"""Check the standalone board probes under the local Coral QEMU machine."""

import argparse
import os
import struct
import subprocess
import tempfile
import time
from pathlib import Path

from handoff import ARENA, ARENA_END, FB, FRAME, GUARD, KERNEL, Machine, symbol
from inputs import require, sha

IMAGE = Path("Image.audited")
CASES = {
    "flame": None,
    "touch": "-ts /soc/spi@890000/touchscreen@0 status disabled",
    "buttons": "-tx /soc/gpio_keys/vol_up gpios 6c2 5 1",
    "cpu": "-tx /cpus/cpu@100 reg 0 0",
    "pool": "-tx /reserved-memory/adsp_region alloc-ranges 1 30000000 0 1000",
    "ok": None,
}


TOUCH_CASES = {
    "flame": None,
    "gpio": "-tx /soc/spi@890000/touchscreen@0 st,switch_gpio 38 7f 0",
    "voltage": "-tx /soc/rpmh-regulator-ldoa14/regulator-pm8150-l14 regulator-max-microvolt 1",
    "range": None,
    "duplicate": None,
    "ok": None,
}


PANEL = "/soc/qcom,mdss_mdp@ae00000/qcom,mdss_dsi_s6e3hc2/qcom,mdss-dsi-display-timings"
PANEL_CASES = {
    "flame": None,
    "rate": f"-tx {PANEL}/timing@1 qcom,mdss-dsi-panel-framerate 3c",
    "route": "-tx /soc/qcom,dsi-display-primary qcom,platform-te-gpio 38 9 0",
    "slice": f"-tx {PANEL}/timing@1 qcom,mdss-dsc-slice-height 20",
    "mux": None, "output": None, "quiet": None, "stuck": None,
    "other": None, "lost": None, "hz60": None, "ok": None,
}


BANK_CASES = {
    "flame": None,
    "high": "-tx /reserved-memory/hyp_mem reg 0 c0000000 0 1000",
    "dma": "-tx /reserved-memory/hyp_mem reg 0 babff000 0 1000",
    "name": "-ts /reserved-memory/adsp_region compatible other",
    "small": "-tx /memory reg 0 80000000 0 3cc00000 0 c1000000 1 3f000000",
    "ok": None,
}


SOC_CASES = {
    "flame": None,
    "cpu": CASES["cpu"],
    "pool": CASES["pool"],
    "flat": None,
    "partial": None,
    "ok": None,
}


def run(scenario, quick, kind):
    touch, soc = kind == "touch", kind == "soc"
    cases = PROFILES[kind]
    os.environ.pop("CORAL_TEST_PANEL", None)
    if kind == "panel":
        os.environ["CORAL_TEST_PANEL"] = "forbid" if cases[scenario] or scenario == "flame" else scenario
    os.environ.pop("CORAL_TEST_AFF1", None)
    if soc and scenario != "flat":
        os.environ["CORAL_TEST_AFF1"] = "1"
    if touch:
        os.environ["CORAL_TEST_TOUCH"] = "stop" if cases[scenario] else scenario
    with tempfile.TemporaryDirectory() as tmp:
        wd = Path(tmp)
        dtb = wd / "fixture.dtb"
        board = "flame11" if scenario == "flame" else "coral10"
        dtb.write_bytes(Path(board + "-fixture.dtb").read_bytes())
        if cases[scenario]:
            flag, *edits = cases[scenario].split()
            subprocess.run(["fdtput", flag, dtb, *edits], check=True)
        cores = (4 if scenario == "partial" else 8) if soc else 1
        m = Machine(wd, IMAGE, dtb, pixel=True, cpus=cores)
        try:
            start = time.monotonic()
            m.cmd("cont")
            if scenario == "flame":
                target = KERNEL + symbol(IMAGE, "stop")
                time.sleep(0.8)
                regs = m.registers()
                require(
                    any(f"PC={pc:016x}" in regs for pc in (target, target + 4)),
                    "wrong board didn't park",
                )
                require(not any(m.read(FB, FRAME)), "wrong board drew to screen")
            else:
                addr = KERNEL + symbol(IMAGE, "evidence")
                while m.read(addr + (60 if touch else 40), 4) != struct.pack("<I", 1):
                    require(time.monotonic() - start < 10, "no results")
                    time.sleep(0.05)
                if soc:
                    d = struct.unpack("<11I", m.read(addr, 44))
                    print(scenario, *d)
                    expected = {
                        "cpu": (0, 0, 0, 0, 0),
                        "pool": (0, 0, 0, 0, 0),
                        "flat": (65537, 1, 0, 0, 254),
                        "partial": (65537, 1, 14, 0, 240),
                        "ok": (65537, 1, 254, 0, 0),
                    }
                    require(d[:5] == expected[scenario], "unexpected CPU affinities")
                    require(min(d[6:9]) > 0 and not d[9], "copy mismatch or missing timings")
                elif kind == "panel":
                    d = struct.unpack("<11I", m.read(addr, 44))
                    print(scenario, *d)
                    if cases[scenario]:
                        require(not any(d[:-1]), "invalid mode/route reached the pin")
                    elif scenario in ("mux", "output"):
                        require(d[:3] == ((2, 0, 0) if scenario == "mux" else (2, 1, 1))
                                and not any(d[3:-1]), "invalid pin configuration accepted")
                    else:
                        require(d[:3] == (2, 1, 0), "panel route")
                        if scenario in ("quiet", "stuck"):
                            require(not any(d[3:-1]), "flat line counted")
                        elif scenario in ("lost", "other"):
                            require(d[3] == 49 and d[7] < 46 and not d[9], "false TE rate")
                        else:
                            hz = 60 if scenario == "hz60" else 90
                            require(d[3] == 49 and abs(d[4] - 1000000/hz) < 280 and
                                    d[5] <= d[4] <= d[6] and d[7] >= 46 and d[8:10] == (hz, 1),
                                    "TE cadence")
                elif kind == "banks":
                    d = struct.unpack("<11I", m.read(addr, 44))
                    print(scenario, *d)
                    want = [972, 3072, 5120, 6092, 26, 8, 228, 255, 1, 1, 1]
                    if scenario != "ok":
                        want[9] = 0
                        if scenario in ("high", "dma"):
                            want[8] = 0
                        elif scenario == "name":
                            want[6:8] = [212, 254]
                        elif scenario == "small":
                            want[1:4] = [3088, 5104, 6076]
                    require(d == tuple(want), "wrong bank accounting")
                elif touch:
                    d = struct.unpack("<16I", m.read(addr, 64))
                    print(scenario, *(f"{v:x}" for v in d))
                    want = [
                        1,
                        0x3C0,
                        0x18280,
                        1,
                        1,
                        0x01010101,
                        0x10407040,
                        0x20001,
                        0x80008000,
                        1,
                        0x85F20000,
                        0x20000,
                        0x40300,
                        0x40330,
                        0,
                        1,
                    ]
                    if cases[scenario]:
                        want = [0] * 15 + [1]
                    elif scenario == "range":
                        want[10] = 0x85F38000
                        want[12:15] = [0, 0, 1]
                    elif scenario == "duplicate":
                        want[12:15] = [0, 0, 4]
                    require(tuple(want) == d, "wrong register or lookup result")
                else:
                    d = struct.unpack("<11I", m.read(addr, 44))
                    print(scenario, *d)
                    want = [4096, 2, 26, 8, 19, 8, 3, 1, 2]
                    if scenario != "ok":
                        want[
                            {"touch": 7, "buttons": 6, "cpu": 5, "pool": 0}[scenario]
                        ] = 768 if scenario == "pool" else 0
                    require(d[:9] == tuple(want), "wrong FDT report")
                frame = m.read(FB, FRAME)
                accent = bytes.fromhex("b8e657ff" if scenario in ("ok", "hz60") else "61adffff")
                require(
                    frame[:4] == frame[-4:] == accent and frame.count(accent) > 140000,
                    "wrong display",
                )
                if scenario == "ok":
                    Path("frame.bgra").write_bytes(frame)
            for addr in (FB - GUARD, FB + FRAME, ARENA - GUARD, ARENA, ARENA_END):
                require(m.read(addr, GUARD) == b"\xa5" * GUARD, "RAM guard changed")
            if scenario == "ok" and not quick:
                require(m.p.wait(timeout=55) == 0, "reset")
                elapsed = time.monotonic() - start
                require(29 <= elapsed <= 55, "reset timing")
                print(f"Reset after {elapsed:.1f}s")
            print("PASS", scenario)
        finally:
            m.close()


PROFILES = {"touch": TOUCH_CASES, "soc": SOC_CASES, "platform": CASES, "banks": BANK_CASES, "panel": PANEL_CASES}

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("kind", choices=tuple(PROFILES))
    parser.add_argument("--quick", action="store_true")
    args = parser.parse_args()
    print("Image SHA-256", sha(IMAGE.read_bytes()))
    for case in PROFILES[args.kind]:
        run(case, args.quick, args.kind)
