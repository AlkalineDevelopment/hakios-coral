#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""The list of inserted libraries, and each library against local stand-ins."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import inject

FLAGS = ["-Wall", "-Wextra", "-Werror", "-O2", "-fblocks", "-fvisibility=hidden", "-Idrivers",
         "-DCORAL_DISPLAY_COMPONENT", "-DCORAL_DISPLAY_TEST", "-fsanitize=address,undefined",
         "-fno-sanitize-recover=all"]
MAC = ["-framework", "Foundation", "-framework", "CoreFoundation", "-lobjc"]
ROW = "libcoral-display.dylib SpringBoard display _backlight_init\n"


class Manifest(unittest.TestCase):
    def test_bad_lists(self):
        for text in ("", ROW * 2, ROW + "libcoral-other.dylib SpringBoard lock _x\n",
                     ROW + "libcoral-edr.dylib backboardd lock\n",
                     ROW + "libcoral-edr.dylib backboardd always _x\n",
                     ROW + "../libcoral-edr.dylib backboardd lock _x\n",
                     ROW + "libcoral-edr.dylib back;boardd lock _x\n",
                     ROW + 'libcoral-edr.dylib back"boardd lock _x\n',
                     ROW + "libcoral-edr.dylib backboardd lock -x\n",
                     "libcoral-edr.dylib backboardd lock _x\n"):
            with self.subTest(text=text), self.assertRaises(ValueError):
                inject.parse(text)
        apps = "libcoral-apps.dylib *.app lock _x\n"
        self.assertEqual(inject.profile(inject.parse(ROW + apps)),
                         "/private/preboot/libcoral-display.dylib SpringBoard;/private/preboot/libcoral-apps.dylib *.app")
        for text in (apps + ROW, ROW + apps.replace("*.app", "*"), ROW + apps.replace("*.app", "Comp*.app")):
            with self.subTest(text=text), self.assertRaises(ValueError):
                inject.parse(text)
        many = [inject.Entry(f"libcoral-{'a' * 24}.dylib", "x" * 32, "lock", ("_x",))] * 60
        with self.assertRaises(ValueError):
            inject.profile(many)

class PosterStore(unittest.TestCase):
    def test_renamed_once(self):
        with tempfile.TemporaryDirectory() as td:
            exe, scratch = Path(td) / "test", Path(td) / "data"
            subprocess.run(["clang", "-std=gnu11", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            "tests/poster_store.c", "-o", exe], cwd=ROOT, check=True)
            scratch.mkdir()
            subprocess.run([exe, scratch], check=True, stdout=subprocess.DEVNULL)

    def test_screen_cache(self):
        with tempfile.TemporaryDirectory() as td:
            exe = Path(td) / "test"
            subprocess.run(["clang", "-std=gnu11", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            "tests/screen_cache.c", "-o", exe], cwd=ROOT, check=True)
            subprocess.run([exe], check=True, stdout=subprocess.DEVNULL)


@unittest.skipUnless(sys.platform == "darwin", "needs the Objective-C runtime")
class Libraries(unittest.TestCase):
    def check(self, source, program, cases, frameworks=(), args=()):
        """Each library checks its program's name, so the test takes that name."""
        for case in cases:
            with self.subTest(source=source, case=case), tempfile.TemporaryDirectory() as td:
                exe = Path(td) / ("Other" if case == "OTHER_PROGRAM" else program)
                subprocess.run(["clang", *FLAGS, *([f"-D{case}"] if case else []), source, *frameworks,
                                "-o", exe], cwd=ROOT, check=True)
                subprocess.run([exe, *args], check=True, stdout=subprocess.DEVNULL)

    def test_springboard(self):
        self.check("tests/lockscreen.m", "SpringBoard",
                   ("", "WRONG_TYPE", "WRONG_ADDRESS", "WITH_METAL", "UNREADABLE", "OTHER_PROGRAM"),
                   MAC, ("-CoralExisting", "42"))

    def test_poster(self):
        self.check("tests/poster.m", "PosterBoard",
                   ("", "MISMATCH", "NO_DEFAULT", "WITH_METAL", "COMPOSITOR_ONLY", "OTHER_PROGRAM"), MAC)

    @unittest.skipUnless(sys.platform == "darwin", "QuartzCore")
    def test_wallpaper(self):
        with tempfile.TemporaryDirectory() as td:
            exe = Path(td) / "wallpaper"
            subprocess.run(["clang", "-fblocks", "-Wall", "-Wextra", "-Werror", "-O1", "-DCORAL_WALLPAPER_TEST",
                            "-DCORAL_DISPLAY_COMPONENT", "-Idrivers", "-fsanitize=address,undefined",
                            "-fno-sanitize-recover=all", "tests/wallpaper.m", *MAC, "-framework", "QuartzCore",
                            "-framework", "CoreGraphics", "-o", exe], cwd=ROOT, check=True)
            self.assertEqual(subprocess.run([exe], check=True, capture_output=True, text=True).stdout, "wallpaper PASS\n")

    def test_apps_load_nothing_while_they_start(self):
        # A dlopen from another thread can lock up with the main thread's start (run 184).
        for name in ("apps.c", "dictation.m"):
            text = (ROOT / "user" / name).read_text()
            self.assertNotIn("dlopen(", text, name)
            self.assertNotIn("dispatch_get_global_queue", text, name)

    def test_dictation(self):
        with tempfile.TemporaryDirectory() as td:
            exe = Path(td) / "dictation"
            subprocess.run(["clang", "-fblocks", "-Wall", "-Wextra", "-Werror", "-O1", "-DCORAL_DICTATION_TEST",
                            "-DCORAL_DISPLAY_COMPONENT", "-Idrivers", "-fsanitize=address,undefined",
                            "-fno-sanitize-recover=all", "tests/dictation.m", *MAC, "-o", exe], cwd=ROOT, check=True)
            self.assertEqual(subprocess.run([exe], check=True, capture_output=True, text=True).stdout, "dictation PASS\n")

    def test_motion(self):
        with tempfile.TemporaryDirectory() as td:
            exe = Path(td) / "motion"
            subprocess.run(["clang", "-fblocks", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function", "-O1",
                            "-Dsysctlbyname=fake_sysctl", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            "tests/motion.c", "-framework", "CoreFoundation", "-o", exe], cwd=ROOT, check=True)
            self.assertEqual(subprocess.run([exe], check=True, capture_output=True, text=True).stdout, "motion PASS\n")

    @unittest.skipUnless(sys.platform == "darwin", "XPC")
    def test_bluetooth(self):
        with tempfile.TemporaryDirectory() as td:
            exe = Path(td) / "bluetooth"
            subprocess.run(["clang", "-Wall", "-Wextra", "-Werror", "-O1", "-fsanitize=address,undefined",
                            "-fno-sanitize-recover=all", "tests/bluetooth.c", "-framework", "CoreFoundation",
                            "-framework", "IOKit", "-o", exe], cwd=ROOT, check=True)
            self.assertEqual(subprocess.run([exe], check=True, capture_output=True, text=True).stdout, "bluetooth PASS\n")

    @unittest.skipUnless(sys.platform == "darwin", "SystemConfiguration")
    def test_network(self):
        with tempfile.TemporaryDirectory() as td:
            exe = Path(td) / "network"
            subprocess.run(["clang", "-Wall", "-Wextra", "-Werror", "-O1", "-Wno-unused-function", "-fsanitize=address,undefined",
                            "-fno-sanitize-recover=all", "tests/network.c", "-framework", "CoreFoundation", "-o", exe],
                           cwd=ROOT, check=True)
            out = subprocess.run([exe, str(Path(td).resolve() / "settings.plist")], check=True, capture_output=True, text=True)
            self.assertIn("network PASS", out.stdout)

    def test_edr(self):
        self.check("tests/edr.c", "backboardd", ("", "NO_LIBRARY", "NO_SYMBOL", "OTHER_PROGRAM"))


if __name__ == "__main__":
    unittest.main()
