#!/usr/bin/env python3
"""Check the same reservation code the ABL image executes, with ASan and UBSan."""

import os
import struct
import subprocess
import tempfile
import unittest
from pathlib import Path

LAB = Path(os.environ.get("CORAL_LAB", "~/Developer/coral-lab")).expanduser().resolve()
ROOT = Path(__file__).resolve().parents[1]
GOOGLE = LAB / "private/google"


class MapTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        lib = LAB / "refs/dtc/libfdt"
        cls.tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.tmp.cleanup)
        cls.binary = Path(cls.tmp.name) / "map"
        subprocess.run(
            [
                "clang",
                "-std=gnu11",
                "-O1",
                "-Wall",
                "-Wextra",
                "-Werror",
                "-fsanitize=address,undefined",
                "-fno-sanitize-recover=all",
                f"-I{lib}",
                ROOT / "tests/map.c",
                ROOT / "loader/layout.c",
                lib / "fdt.c",
                lib / "fdt_ro.c",
                lib / "fdt_check.c",
                "-o",
                cls.binary,
            ],
            check=True,
        )
        cls.good = (GOOGLE / "coral10-fixture.dtb").read_bytes()

    def check(self, expected, data=None, edits=()):
        path = Path(self.tmp.name) / "case.dtb"
        path.write_bytes(self.good if data is None else data)
        for edit in edits:
            flag, node, key, *vals = edit.split()
            subprocess.run(["fdtput", flag, path, node, key, *vals], check=True)
        r = subprocess.run(
            [self.binary, path], check=False, capture_output=True, text=True
        )
        self.assertEqual(r.stderr, "")
        self.assertEqual(r.returncode, expected, r.stdout)
        if expected == 1:
            self.assertEqual(
                r.stdout.strip(),
                "accepted=0 banks=0 fixed=0 pools=0 memreserve=0 arena=0 fb=0",
            )
        return r.stdout.strip()

    def profile(self, *changes, mode="profile"):
        path = Path(self.tmp.name) / "board.dtb"
        path.write_bytes(self.good)
        for change in changes:
            flag, *args = change.split()
            subprocess.run(["fdtput", flag, path, *args], check=True)
        return tuple(
            map(int, subprocess.check_output([self.binary, path, mode]).split())
        )

    def test_tsens_only_on_verified_phone(self):
        self.assertEqual(self.profile(mode="tsens"), (1, 1, 0, 0))
        for edit in (
            "-tx /soc/tsens@c222000 reg c222000 4 c265000 1ff",
            "-tx /soc/tsens@c223000 reg c223000 4 c265000 7f",
            "-ts /soc/tsens@c223000 reg-names tsens_tm_physical tsens_srot_physical",
            "-ts /soc/tsens@c222000 status disabled",
            "-ts /soc/tsens@c223000 compatible qcom,tsens",
            "-r /soc/tsens@c223000",
        ):
            self.assertEqual(self.profile(edit, mode="tsens"), (0, 0, 0, 0), edit)

    def test_osm_only_on_coral_clock_layout(self):
        self.assertEqual(self.profile(mode="osm"), (1,))
        for edit in (
            "-tx /soc/qcom,cpucc reg 18321000 1400 18323000 1400 18325800 1400 18327000 1400",
            "-tx /soc/qcom,cpucc reg 18321000 1400 18323000 100 18325800 1400 18327800 1400",
            "-ts /soc/qcom,cpucc reg-names osm_l3_base osm_perfcl_base osm_pwrcl_base osm_perfpcl_base",
            "-ts /soc/qcom,cpucc compatible qcom,cpufreq-epss",
            "-ts /soc/qcom,cpucc status disabled",
            "-r /soc/qcom,cpucc",
        ):
            self.assertEqual(self.profile(edit, mode="osm"), (0,), edit)

    def test_gauge_only_on_reviewed_bus(self):
        bus = "/soc/i2c@89c000"
        part = f"{bus}/max1720x@36"
        pads = "/soc/pinctrl@03000000/qupv3_se7_i2c_pins/qupv3_se7_i2c"
        self.assertEqual(self.profile(mode="gauge"), (1,))
        for edit in (
            f"-ts {bus} status disabled", f"-tx {bus} reg 89c000 2000",
            f"-tx {bus} clocks 1b 59 1b 79 1b 7a", f"-tx {bus} qcom,clk-freq-out 186a0",
            f"-ts {part} status disabled", f"-tx {part} reg b 36", f"-r {part}",
            f"-ts {part} reg-names nvram m5db", f"-d {part} maxim,max1730x-compat",
            f"-ts {pads}_active/mux function gpio", f"-d {pads}_sleep/config bias-pull-up",
            f"-ts {pads}_active/config pins gpio99 gpio100", f"-tx {bus} pinctrl-0 25e",
        ):
            self.assertEqual(self.profile(edit, mode="gauge"), (0,), edit)

    def test_skin_adc(self):
        adc = "/soc/qcom,spmi@c440000/qcom,pm8150l@4/vadc@3100"
        channel = f"{adc}/sdm_therm"
        self.assertEqual(self.profile(mode="skin"), (1,))
        for edit in (
            f"-tx {adc} reg 3500 100", f"-tx {adc} qcom,adc-vdd-reference 700",
            f"-tx {channel} reg 4d", f"-tx {channel} qcom,pre-scaling 1 3",
            f"-tx {channel} qcom,hw-settle-time 12c", f"-d {channel} qcom,ratiometric",
            "-tx /soc/thermal-zones/sdm-therm thermal-sensors 6af 4d",
            "-tx /soc/thermal-zones/sdm-therm-monitor thermal-sensors 1 4e",
            "-d /soc/thermal-zones/sdm-therm-monitor thermal-sensors",
            "-tx /soc/qcom,spmi@c440000 qcom,ee 1",
        ):
            self.assertEqual(self.profile(edit, mode="skin"), (0,), edit)

    def test_charge_limit_profile(self):
        bms = "/soc/qcom,spmi@c440000/qcom,pm8150b@2/google,bms"
        self.assertEqual(self.profile(mode="fcc"), (1,))
        for edit in (
            f"-tx {bms}/sm8150_bms,chgr@1000 reg 1100 100",
            f"-ts {bms} compatible qcom,smb5",
            "-tx /soc/google,charger google,thermal-mitigation 0",
            "-tx /soc/google,charger google,chg-cc-tolerance 0",
            "-d /soc/google,charger google,chg-cc-tolerance",
            "-tx /soc/google,battery google,chg-cc-limits 0",
            "-tx /soc/google,battery google,fv-uv-resolution 0",
            "-tx /soc/google,battery google,chg-temp-limits 0",
        ):
            self.assertEqual(self.profile(edit, mode="fcc"), (0,), edit)

    def test_coral_lmh(self):
        self.assertEqual(self.profile(mode="lmh"), (1,))
        hw = "/soc/qcom,cpucc/qcom,limits-dcvs@18350800"
        zones = "/soc/thermal-zones"
        cpu = f"{zones}/cpu-1-2-step"
        for change in (
            f"-tx {hw} qcom,affinity 0", f"-tx {hw} reg 18358800 1000 18323000 1000",
            f"-ts {hw} status disabled", f"-tx {hw} qcom,legacy-lmh-enable 1",
            f"-tx {hw} qcom,plat-mitigation-disable 1", f"-tx {hw} interrupts 0 20 4",
            f"-tx {hw} interrupt-parent 45", f"-tx {hw} interrupts-extended 45 0 21 4",
            "-tx /soc/interrupt-controller@0xb220000 interrupt-parent 1",
            "-tx /soc/qcom,cpucc interrupt-parent 45",
            f"-tx {hw} isens_vref_1p8-supply 6e", f"-d {hw} isens-vref-0p8-settings",
            f"-tx {hw} isens-vref-1p8-settings 1b7740 1b7740 0",
            "-tx /soc/rpmh-regulator-ldoa5 qcom,mode-threshold-currents 0 6000",
            "-tx /soc/rpmh-regulator-ldoa12/regulator-pm8150-l12-ao qcom,set 3",
            "-tx /soc/rpmh-regulator-ldoa5/regulator-pm8150-l5-ao regulator-min-microvolt 0",
            "-ts /soc/rpmh-regulator-ldoa5/regulator-pm8150-l5-ao status disabled",
            "-tx /soc/mailbox@18220000 qcom,drv-id 3",
            "-tx /cpus/cpu@600 qcom,lmh-dcvs 5", "-d /cpus/cpu@0 qcom,lmh-dcvs",
            f"-tx {zones}/lmh-dcvs-00/trips/active-config temperature 13880",
            f"-tx {zones}/lmh-dcvs-01/trips/active-config hysteresis 0",
            f"-tx {zones}/lmh-dcvs-01 thermal-sensors 5",
            f"-tx {cpu} thermal-sensors bf 8",
            f"-tx {cpu}/trips/cpu12-config temperature 13880",
            f"-tx {cpu}/cooling-maps/cpu12_cdev cooling-device 18 fffffffe fffffffe",
            f"-d {zones}/cpu-1-6-step/trips/cpu16-config hysteresis",
            f"-tx {zones}/pop-mem-step polling-delay-passive 0",
            f"-tx {zones}/pop-mem-step/trips/pop-trip temperature 1",
            f"-tx {zones}/pop-mem-step/cooling-maps/pop_cdev7 cooling-device 1a ffffffff fffffffe",
        ):
            self.assertEqual(self.profile(change, mode="lmh"), (0,), change)

    def test_pixel_thermal_policy(self):
        for name in ("lmh", "osm", "l3", "cache", "rails", "lmh_power", "governor"):
            exe = Path(self.tmp.name) / name
            subprocess.run([
                "clang", "-std=c11", "-O1", "-Wall", "-Wextra", "-Werror",
                "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                ROOT / f"tests/{name}.c", "-o", exe,
            ], check=True)
            subprocess.run([exe], check=True)

    def test_gauge_bus(self):
        base = Path(os.environ.get("HAKIOS", LAB / "hakios-dev"))
        exe = Path(self.tmp.name) / "gauge"
        subprocess.run([
            "clang", "-std=gnu11", "-O1", "-Wall", "-Wextra", "-Werror",
            "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
            "-iquote", base / "drivers/board", "-iquote", base / "workbench",
            ROOT / "tests/gauge.c", "-o", exe,
        ], check=True)
        subprocess.run([exe], check=True)

    def test_both_banks(self):
        expected = (0xBCC00000, 0xC0000000, 0x200000000, 228 << 20, 255, 1, 1, 1)
        self.assertEqual(self.profile(mode="banks"), expected)
        # Ordering is irrelevant. Half-open reservations may end at a bank boundary.
        for edit in (
            "-tx /memory reg 0 c0000000 1 40000000 0 80000000 0 3cc00000",
            "-tx /reserved-memory/hyp_mem reg 0 ac700000 0 100000",
            "-tx /reserved-memory/hyp_mem reg 0 bac00000 0 100000",
        ):
            self.assertEqual(self.profile(edit, mode="banks"), expected)
        for edit in (
            "-tx /memory reg 0 80000000 0 3b000000 0 c0000000 1 40000000",
            "-tx /memory reg 0 80000000 0 3cc00000 0 c1000000 1 3f000000",
            "-tx /memory reg 0 80000000 0 3cc00000 0 c0000000 1 3fffffff",
            "-tx /reserved-memory/hyp_mem reg 0 ac700000 0 100001",
            "-tx /reserved-memory/hyp_mem reg 0 babfffff 0 1",
            "-tx /reserved-memory/hyp_mem reg 0 c0000000 0 1000",
            "-tx /reserved-memory/hyp_mem reg 1 fffff000 0 1000",
            "-tx /reserved-memory/adsp_region size 0 1400000",
            "-tx /reserved-memory/linux,cma alignment 0 800000",
            "-tx /reserved-memory/mem_dump_region alignment 0 800000",
            "-tx /reserved-memory/adsp_region alloc-ranges 0 0 0 80000000",
            "-tx /reserved-memory/adsp_region no-map",
            "-d /reserved-memory/adsp_region reusable",
            "-ts /reserved-memory/adsp_region compatible unknown",
            "-tx /memory linux,usable-memory 1 0 0 2000000",
            "-tx /chosen linux,usable-memory-range 1 0 0 2000000",
        ):
            with self.subTest(edit=edit):
                self.assertEqual(self.profile(edit, mode="banks")[-1], 0)
        self.assertEqual(self.profile("-tx /chosen linux,initrd-start 0 bfffffff",
                                      "-tx /chosen linux,initrd-end 0 c0000001",
                                      mode="banks")[-1], 0)

    def test_upper_bank_boundary(self):
        end = 1 << 32
        for edits, expected in [
            (["-tx /reserved-memory/hyp_mem reg 1 fffff000 0 1000"], end - 4096),
            (["-tx /reserved-memory/hyp_mem reg 2 0 0 1000"], end),
            (["-tx /chosen linux,initrd-start 1 fff00000",
              "-tx /chosen linux,initrd-end 2 0"], end - 1048576),
            (["-tx /memory reg 0 80000000 0 3cc00000 0 c0000000 1 3fffffff"], end - 1),
        ]:
            with self.subTest(edits=edits):
                self.assertEqual(self.profile(*edits)[0], expected)

    def test_capacity(self):
        self.assertEqual(self.profile(), (1 << 32, 1, 1, 1))
        for edits, expected in [
            (["-tx /memory reg 0 80000000 0 40000000 1 0 0 a0000000"], 0xA0000000),
            (["-tx /reserved-memory/hyp_mem reg 1 40000000 0 1000"], 0x40000000),
            (["-tx /reserved-memory/hyp_mem reg 0 ffffffff 0 1000"], 0),
            (
                ["-tx /reserved-memory/adsp_region alloc-ranges 1 18040000 0 1000"],
                0x18040000,
            ),
            (
                [
                    "-tx /chosen linux,initrd-start 1 2580000",
                    "-tx /chosen linux,initrd-end 1 2600000",
                ],
                0x2580000,
            ),
            (["-tx /memory reg 0 80000000 0 40000000 1 1000 0 a0000000"], 0),
        ]:
            with self.subTest(edits=edits):
                self.assertEqual(self.profile(*edits)[0], expected)

    def test_named_memory_bank(self):
        path = Path(self.tmp.name) / "named.dtb"
        path.write_bytes(self.good)
        subprocess.run(["fdtput", "-c", path, "/memory@80000000"], check=True)
        subprocess.run(
            [
                "fdtput",
                "-tx",
                path,
                "/memory@80000000",
                "reg",
                "0",
                "80000000",
                "0",
                "3cc00000",
                "0",
                "c0000000",
                "1",
                "40000000",
            ],
            check=True,
        )
        self.check(1, data=path.read_bytes())
        subprocess.run(["fdtput", "-r", path, "/memory"], check=True)
        self.check(0, data=path.read_bytes())

    def test_wiring(self):
        st = "/soc/spi@890000/touchscreen@0"
        for index, changes in enumerate(
            (
                [
                    "-tx /cpus/cpu@100 reg 0 0",
                    "-ts /cpus/cpu@700 enable-method wrong",
                    "-tx /cpus/cpu@200 reg 0 201",
                ],
                [
                    "-tx /soc/gpio_keys/vol_up gpios 6c2 7 1",
                    "-tx /soc/qcom,spmi@c440000 qcom,ee 1",
                    "-tx /soc/qcom,spmi@c440000/qcom,pm8150@0/qcom,power-on@800/qcom,pon_2 linux,code 73",
                ],
                [
                    "-ts /soc/spi@890000 status disabled",
                    f"-tx {st} interrupt-parent 39",
                    f"-tx {st} st,reset-gpio 38 7e 0",
                    f"-d {st} st,irq-gpio",
                    f"-ts {st} compatible focaltech",
                    f"-tx {st} st,disp-rate-gpio 38 7f 0",
                    f"-tx {st} avdd-supply f8",
                    f"-tx {st} vdd-supply 4b9",
                    "-tx /soc/mailbox@18220000 qcom,drv-id 0",
                    "-tx /soc/qcom,cmd-db@c3f000c reg c3f0000 8",
                    "-tx /soc/qcom,gcc reg 100000 1000",
                    "-d /reserved-memory/xbl_aop_mem no-map",
                    "-ts /soc/rpmh-regulator-ldoa14 qcom,resource-name ldoa15",
                    "-tx /soc/rpmh-regulator-ldoa17/regulator-pm8150-l17 regulator-min-microvolt 1000",
                ],
            ),
            1,
        ):
            expected = [1 << 32, 1, 1, 1]
            expected[index] = 0
            for change in changes:
                with self.subTest(change=change):
                    self.assertEqual(self.profile(change), tuple(expected))

    def test_google_and_synthetic_trees(self):
        self.assertEqual(
            self.check(0),
            "accepted=1 banks=2 fixed=26 pools=8 memreserve=0 arena=1 fb=9c400000",
        )
        for name in ("coral10", "flame11-fixture", "sm8150-v2", "sm8150"):
            with self.subTest(name=name):
                self.check(1, (GOOGLE / f"{name}.dtb").read_bytes())

    def test_board_and_geometry(self):
        timing = "/soc/qcom,mdss_mdp@ae00000/qcom,mdss_dsi_s6e3hc2/qcom,mdss-dsi-display-timings/timing@0"
        for change in [
            "-ts /soc/qcom,msm-pcm-routing qcom,msm-pcm-config flame",
            "-ts /psci method hvc",
            "-tx /soc/timer clock-frequency 1",
            "-tx /soc/interrupt-controller@17a00000 reg 17a00000 10000 17a60000 1000",
            "-tx /reserved-memory #address-cells 1",
            "-tx /reserved-memory/cont_splash_region reg 0 9c000000 0 2400000",
            "-tx /reserved-memory/cont_splash_region reg 0 9c400000 0 1000000",
            "-tx /reserved-memory/disp_rdump_region reg 0 9c400000 0 ffffffff",
            f"-tx {timing} qcom,mdss-dsi-panel-width 438",
            f"-tx {timing} qcom,mdss-dsi-panel-height 8e8",
        ]:
            with self.subTest(change=change):
                self.check(1, edits=[change])

    def test_timer_wiring(self):
        for timer in ("b", "0", "2", "13", "ffffffff"):
            with self.subTest(timer=timer):
                self.check(
                    4,
                    edits=[
                        f"-tx /soc/timer interrupts 1 1 f08 1 2 f08 1 {timer} f08 1 0 f08"
                    ],
                )
        self.check(4, edits=["-d /soc/timer interrupts"])

    def test_ufs_controller(self):
        node = "/soc/ufshc@1d84000"
        for change in [
            f"-ts {node} compatible generic",
            f"-ts {node} status disabled",
            f"-d {node} status",
            f"-tx {node} reg 1d85000 2500",
            f"-tx {node} reg 1d84000 30",
            f"-tx {node} interrupts 0 109 1",
            f"-tx {node} lanes-per-direction 1",
        ]:
            with self.subTest(change=change):
                self.check(5, edits=[change])

    def test_bad_ram_map(self):
        for change in [
            "-tx /memory reg ffffffff fffff000 0 2000",
            "-tx /memory reg 0 0 0 0",
            "-tx /memory reg 0 80000000 0 40000000 0 a0000000 0 100000",
            "-tx /memory reg 0 80000000 0 1000000",
            "-tx /reserved-memory/hyp_mem reg 0 9c400000 0 1000",
            "-tx /reserved-memory/hyp_mem reg 0 9c400000 0",
            "-d /reserved-memory/adsp_region alloc-ranges",
            "-tx /reserved-memory/adsp_region alloc-ranges ffffffff ffff0000 0 20000",
            "-tx /chosen linux,initrd-start 0 82000000",
            "-tx /reserved-memory ranges 1",
        ]:
            with self.subTest(change=change):
                self.check(1, edits=[change])

    def test_map_blocks_arena_but_can_report(self):
        for changes in [
            ["-tx /memory reg 0 80000000 0 3cc00000"],
            ["-tx /reserved-memory/adsp_region alloc-ranges 0 ffffffff 0 1000"],
            ["-tx /reserved-memory/hyp_mem reg 1 3fffffff 0 200"],
            [
                "-tx /chosen linux,initrd-start 1 10000",
                "-tx /chosen linux,initrd-end 1 20000",
            ],
        ]:
            with self.subTest(changes=changes):
                self.check(3, edits=changes)

    def test_half_open_reservations(self):
        self.check(0, edits=["-tx /reserved-memory/hyp_mem reg 1 40000000 0 1000"])
        self.check(0, edits=["-tx /reserved-memory/hyp_mem reg 0 fffff000 0 1000"])

    def test_bad_header_and_truncation(self):
        for n in (0, 1, 4, 17, 38, 40, len(self.good) - 1):
            self.check(1, self.good[:n])
        for offset in (0, 4, 8, 12, 16, 32, 36):
            case = bytearray(self.good)
            struct.pack_into(">I", case, offset, 0xFFFFFFFF)
            self.check(1, case)


if __name__ == "__main__":
    unittest.main()
