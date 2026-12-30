#!/usr/bin/env python3
"""The modem's and the Wi-Fi's driver on the host: wire formats, low power, firmware list."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import firmware_pack  # noqa: E402
import wlan_firmware  # noqa: E402

LAB = Path(os.environ.get("CORAL_LAB", Path.home() / "Developer/coral-lab"))
COMMON = Path(os.environ.get("HAKIOS", LAB / "hakios-dev"))
FLAGS = ["clang", "-O1", "-g", "-std=gnu11", "-Wall", "-Wno-unused-function", "-fsanitize=address,undefined",
         "-fno-sanitize-recover=all"]


class RadioTests(unittest.TestCase):
    def run_c(self, name, *extra):
        with tempfile.TemporaryDirectory() as td:
            exe = Path(td) / name
            subprocess.run([*FLAGS, f"tests/radio/{name}.c", *extra, "-o", exe], cwd=ROOT, check=True)
            return subprocess.run([exe], check=True, capture_output=True, text=True).stdout

    def test_low_power(self):
        self.assertIn("PASS low power only when the modem reads it back", self.run_c("dms_test", "-Wextra", "-Werror"))

    def test_buses(self):
        self.assertIn("PASS bus requests", self.run_c("buses_test", "-Wextra", "-Werror"))

    def test_country(self):
        self.assertIn("PASS the country", self.run_c("country_test", "-Wextra", "-Werror"))

    def test_frame_words(self):
        self.assertIn("frame words tests passed", self.run_c("coral_frames_test", "-Wextra", "-Werror"))

    def test_bluetooth_answers(self):
        self.assertIn("PASS answers to bluetoothd", self.run_c("coral_bt_test", "-Wextra", "-Werror"))

    def test_bluetooth_search(self):
        self.assertIn("PASS the search", self.run_c("coral_bt_scan_test", "-Wextra", "-Werror"))

    def test_bluetooth_queues(self):
        """iPadOS-nabu's own test of the packets between bluetoothd and the controller."""
        self.run_c("bt_queue_test")

    def test_wire_formats(self):
        """iPadOS-nabu's own tests, on this copy of its driver."""
        for name in ("ap", "mlme", "scan", "wpa"):
            with self.subTest(name):
                self.run_c(f"wcn3990_{name}_test")

    @unittest.skipUnless((COMMON / "drivers/board/loc.c").exists(), "needs the pinned HakiOS checkout")
    def test_location_service(self):
        with tempfile.TemporaryDirectory() as td:
            (Path(td) / "sys").mkdir()
            (Path(td) / "sys/board").symlink_to(COMMON / "include/board")
            (Path(td) / "sys/systm.h").touch()
            self.assertIn("PASS the location service", self.run_c("coral_gnss_test", f"-I{td}", f"-I{COMMON / 'drivers/board'}"))

    @unittest.skipUnless((COMMON / "drivers/board/qmi.c").exists(), "needs the pinned HakiOS checkout")
    def test_firmware_service(self):
        with tempfile.TemporaryDirectory() as td:
            (Path(td) / "sys").mkdir()
            (Path(td) / "sys/board").symlink_to(COMMON / "include/board")
            self.run_c("wcn3990_wlfw_test", f"-I{td}", str(COMMON / "drivers/board/qmi.c"))

    def test_logs_name_nobody(self):
        """No Wi-Fi address in a format string of the driver."""
        for path in sorted((ROOT / "drivers/radio").glob("*.[ch]")):
            self.assertNotRegex(path.read_text(), r"%02x:%02x", path.name)

    def test_firmware_list(self):
        with tempfile.TemporaryDirectory() as td:
            for _, source, _ in wlan_firmware.FILES:
                (Path(td) / source).write_bytes(b"not the phone's")
            with self.assertRaises(ValueError):
                wlan_firmware.files(Path(td))
        empty = firmware_pack.header("wlan", "x", [], None)
        self.assertIn('{"",0,0,0,0}', empty)
        self.assertNotIn("incbin", empty)
        filled = firmware_pack.header("wlan", "x", [("a", 0, 5, 9, 0x10)], Path("/x/y.bin"))
        self.assertIn('{"a",0u,5u,9u,0x10u}', filled)
        self.assertIn('.incbin \\"/x/y.bin\\"', filled)
        with self.assertRaises(ValueError):
            firmware_pack.header("wlan", "x", [("a", 0, 5, 9, 0x10)], Path('/x/"y.bin'))


if __name__ == "__main__":
    unittest.main(verbosity=2)
