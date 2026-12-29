#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""RAM speed control, frame timing and the display patch. Host only."""
from pathlib import Path
import platform
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
PATCH = ROOT / "patches/0062-refresh-period-and-vector-scaler.patch"
FLAGS = ["-O1", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover=all"]


class RamTest(unittest.TestCase):
    def run_c(self, name, *extra):
        with tempfile.TemporaryDirectory() as folder:
            exe = Path(folder) / name
            subprocess.run(["clang", "-std=gnu11", *FLAGS, *extra, ROOT / f"tests/{name}.c", "-o", exe], check=True)
            return subprocess.run([exe], check=True, capture_output=True, text=True, timeout=120).stdout

    def test_policy(self):
        self.assertEqual(self.run_c("ram"), "RAM speed PASS\n")

    def test_panel(self):
        self.assertEqual(self.run_c("scan"), "scan PASS\n")

    def test_usb(self):
        self.assertEqual(self.run_c("usb"), "USB PASS\n")

    def test_tables(self):
        """The timing lines repeat the RAM steps."""
        ram = (ROOT / "drivers/coral_ram.h").read_text()
        steps = re.findall(r"\{(\d+),\d+\}", ram[ram.index("coral_ram_step[CORAL_RAM_STEPS]={"):ram.index("enum {\n    CORAL_RAM_CPU_MAX")])
        meter = (ROOT / "drivers/coral_meter.h").read_text()
        self.assertEqual(re.search(r"step\[\]=\{([\d,]+)\}", meter)[1].split(","), steps)
        self.assertEqual(len(steps), 11)

    @unittest.skipUnless(platform.machine() in ("arm64", "aarch64"), "vector code for Arm")
    def test_scaler(self):
        # The file as it is after the patch: new lines and the ones around them.
        added = "\n".join(l[1:] for l in PATCH.read_text().splitlines() if l[:1] in ("+", " ") and l[:3] != "+++")
        start = added.index("/* Four pixels of blend() at once")
        with tempfile.TemporaryDirectory() as folder:
            (Path(folder) / "vector.h").write_text(added[start:added.index("#endif", start)])
            self.assertEqual(self.run_c("scale", f"-I{folder}"), "scaler PASS\n")

    def test_period(self):
        """The third number of a refresh is the period, never the counter."""
        text = PATCH.read_text()
        self.assertIn("-\t\targs[4] = (uint32_t) fVSyncCount;", text)
        self.assertIn("+\t\targs[4] = (uint32_t) period;", text)
        self.assertIn("+\t\targs[5] = period >> 32;", text)


if __name__ == "__main__":
    unittest.main()
