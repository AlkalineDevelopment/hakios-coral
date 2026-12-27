#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Check the RAM boot policy, release separation and result classification offline."""

import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from coral_profile import render, validate
from ios_log import CHECKED, outcome


class Profile(unittest.TestCase):
    def setUp(self):
        self.board = {"name": "coral", "soc": "sm8150"}
        self.platform = {"cores": 8, "small_cores": 15, "core_shift": 8, "psci": "smc"}
        self.soc = {"name": "sm8150", "platform": self.platform}
        self.options = {
            "rd": "rd=md0",
            "cpus": "cpus=8",
            "console_screen": "console_screen=1",
            "coral_first": "coral_first=7",
            "apfs_sparse": "apfs_sparse=4194304",
            "launchd_unsecure_cache": "launchd_unsecure_cache=1",
        }

    def test_commands(self):
        clean = validate(self.board, self.soc, self.options)
        self.assertEqual(
            render(clean, "guest"), "rd=md0\nlaunchd_unsecure_cache=1\n"
        )
        self.assertIn(
            "cpus=8 console_screen=1 rd=md0 coral_first=7 apfs_sparse=4194304",
            render(clean, "native"),
        )

    def test_incompatible_target(self):
        for name, wrong in (
            ("cores", 4),
            ("small_cores", 63),
            ("core_shift", 0),
            ("psci", "hvc"),
        ):
            soc = {**self.soc, "platform": {**self.platform, name: wrong}}
            with self.subTest(field=name), self.assertRaises(ValueError):
                validate(self.board, soc, self.options)
        for board in (
            {"name": "flame", "soc": "sm8150"},
            {"name": "coral", "soc": "sm7150"},
        ):
            with self.subTest(board=board), self.assertRaises(ValueError):
                validate(board, self.soc, self.options)

    def test_no_free_form_arguments(self):
        for field in [*self.options, "unknown"]:
            with self.subTest(field=field), self.assertRaises(ValueError):
                validate(self.board, self.soc, {**self.options, field: field + "=0"})
        with self.assertRaises(ValueError):
            validate(self.board, self.soc, {})


class Result(unittest.TestCase):
    def setUp(self):
        self.trace = "\r\n".join(
            [
                "CORAL STAGE PID 1",
                "CORAL STAGE mounted /flash",
                "CORAL STAGE mounted /private/preboot/Cryptexes/OS",
                "CORAL STAGE mounted /private/preboot/Cryptexes/App",
                "CORAL STAGE writable var in RAM",
                "CORAL STAGE OS cache readable",
                "CORAL PROFILE board=qemu-virt soc=qemu-virt active=8",
                "CORAL PROFILE PASS",
                "CORAL CHECK " + CHECKED[0],
                "CORAL RELEASE 27.2.1 / 24B156",
                *("CORAL CHECK " + name for name in CHECKED[1:]),
                "CORAL VOLUMES stage=7 error=0 readonly=3 matched=15 total=15 bytes=9160110",
                "CORAL VOLUMES PASS",
                "",
            ]
        )
        self.boot = self.trace + (
            "CORAL STAGE exec /sbin/launchd\n"
            "Darwin Bootstrapper Version 7\n"
            "panic(cpu 1): launchd_cache_loader[24] exited -- description: Unable to find AMFI\n"
        )

    def test_distinguish_stop_from_success(self):
        self.assertEqual(outcome(self.trace, "24B156", 8), "volumes")
        self.assertEqual(outcome(self.boot, "24B156", 8), "amfi")
        for build, cpus in (("24B119", 8), ("24B156", 4)):
            with self.subTest(build=build, cpus=cpus), self.assertRaises(ValueError):
                outcome(self.boot, build, cpus)

    def test_vmstat(self):
        utility = self.trace.replace(
            "CORAL CHECK " + CHECKED[-2],
            "CORAL CHECK /usr/bin/vm_stat\nCORAL CHECK " + CHECKED[-2],
        ).replace(
            "CORAL VOLUMES stage=",
            "CORAL REQUEST /usr/bin/vm_stat\n"
            "CORAL VMSTAT pid=2 reaped=1 status=0 page=16384 fields=3 bytes=1247\n"
            "CORAL VOLUMES stage=",
        ).replace("15 total=15 bytes=9160110", "16 total=16 bytes=9212814")
        self.assertEqual(outcome(utility, "24B156", 8, True), "vmstat")
        with self.assertRaises(ValueError):
            outcome(utility, "24B156", 8)
        for marker in ("reaped=1", "status=0", "page=16384", "fields=3",
                       "pid=2", "bytes=1247", "CORAL REQUEST", "CORAL CHECK /usr/bin/vm_stat"):
            with self.subTest(marker=marker), self.assertRaises(ValueError):
                outcome(utility.replace(marker, "bad"), "24B156", 8, True)
        with self.assertRaises(ValueError):
            outcome(utility + "panic(cpu 0): fault", "24B156", 8, True)

    def test_boot_checkpoints(self):
        start = self.boot.partition("panic(")[0]
        cache = "Cache sent to launchd successfully\n"
        early = "Early boot complete. Continuing system boot.\n"
        display = "MiniIOMobileFramebuffer: backboardd[65] selector 88 (scalars 1 in)\n"
        swap = "MiniIOMobileFramebuffer: swap 2 layer 0: surface 3 (828x1792 'BGRA')\n"
        for tail in (cache, early, early + cache, cache + early + display + swap + "panic(cpu 0)"):
            with self.assertRaises(ValueError):
                outcome(start + tail, "24B156", 8)
        for tail in ("", display, swap, swap + display, display + swap.replace("surface 3", "surface 0")):
            self.assertEqual(outcome(start + cache + early + tail, "24B156", 8), "early")
        self.assertEqual(outcome(start + cache + early + display + swap, "24B156", 8), "framebuffer")

    def test_coral_read_through_is_separate(self):
        markers = ["CORAL STARTUP RESET ARMED 5400", "virtio-blk: /dev/rvblk0",
                   "CORAL BACKING block=0 offset=0 length=4096 pid=1", "CORAL KERNEL mask=95"]
        log = "\n".join(markers) + "\n" + self.boot.partition("panic(")[0].replace(
            "board=qemu-virt soc=qemu-virt", "board=coral soc=sm8150")
        version = "CORAL STAGE fresh var version ready"
        template = "CORAL STAGE data template ready"
        markers.extend([template, version])
        log = log.replace("CORAL STAGE writable var in RAM", template + "\nCORAL STAGE writable var in RAM")
        log = log.replace("CORAL STAGE OS cache readable", version + "\nCORAL STAGE OS cache readable")
        log += "Cache sent to launchd successfully\nEarly boot complete. Continuing system boot.\n"
        self.assertEqual(outcome(log, "24B156", 8, coral_trace=True), "early")
        for marker in markers:
            with self.subTest(marker=marker), self.assertRaises(ValueError):
                outcome(log.replace(marker, ""), "24B156", 8, coral_trace=True)
        for failure in ["CORAL BACKING ERROR writable disk", "coral: missing APFS block 48", "panic(cpu 3)"]:
            with self.subTest(failure=failure), self.assertRaises(ValueError):
                outcome(log + failure, "24B156", 8, coral_trace=True)
        with self.assertRaises(ValueError):
            outcome(log, "24B156", 8)

    def test_incomplete_or_corrupt_evidence(self):
        for marker in [
            "CORAL PROFILE PASS",
            "board=qemu-virt",
            "CORAL VOLUMES PASS",
            "CORAL STAGE PID 1",
            "Darwin Bootstrapper Version",
            "launchd_cache_loader",
            "CORAL RELEASE",
            "bytes=9160110",
            "mounted /flash",
            "readonly=3",
            "matched=15",
            "CORAL CHECK " + CHECKED[-1],
        ]:
            with self.subTest(marker=marker), self.assertRaises(ValueError):
                outcome(self.boot.replace(marker, "missing"), "24B156", 8)
        for prefix in (
            "CORAL STAGE ERROR",
            "coral: missing APFS block 1",
            "panic(cpu 2)",
        ):
            with self.subTest(prefix=prefix), self.assertRaises(ValueError):
                outcome(prefix + "\n" + self.boot, "24B156", 8)


if __name__ == "__main__":
    unittest.main()
