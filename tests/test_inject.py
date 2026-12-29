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
    def test_profiles(self):
        plain, lock = inject.selected(False), inject.selected(True)
        self.assertEqual([x.program for x in plain], ["SpringBoard"])
        self.assertEqual([x.program for x in lock], ["SpringBoard", "backboardd", "PosterBoard", "CollectionsPoster"])
        self.assertEqual(inject.profile(plain), "/private/preboot/libcoral-display.dylib SpringBoard")
        self.assertEqual(inject.profile(lock), "/private/preboot/libcoral-display.dylib SpringBoard;"
                         "/private/preboot/libcoral-edr.dylib backboardd;"
                         "/private/preboot/libcoral-poster.dylib PosterBoard;"
                         "/private/preboot/libcoral-wallpaper.dylib CollectionsPoster")
        self.assertIn("#define CORAL_INJECT_COUNT 4\n", inject.header(lock))

    def test_kernel_reads_the_same_list(self):
        # The parser in HakiOS common's exec_inject_env, step for step.
        def libraries(conf, name):
            found, p = [], 0
            conf += "\0"
            while conf[p] != "\0":
                while conf[p] in " ;":
                    p += 1
                start = p
                while conf[p] not in "\0 ;":
                    p += 1
                library, matched = conf[start:p], False
                while conf[p] == " ":
                    p += 1
                    word = p
                    while conf[p] not in "\0 ;":
                        p += 1
                    matched |= conf[word:p] == name and bool(name) and bool(library)
                if matched:
                    found.append(library)
            return found
        conf = inject.profile(inject.selected(True))
        for entry in inject.selected(True):
            self.assertEqual(libraries(conf, entry.program), [inject.FOLDER + entry.library])
        for other in ("launchd", "springboard", "PosterBoard2", "Poster", ""):
            self.assertEqual(libraries(conf, other), [])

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
        many = [inject.Entry(f"libcoral-{'a' * 24}.dylib", "x" * 32, "lock", ("_x",))] * 60
        with self.assertRaises(ValueError):
            inject.profile(many)

    def test_command(self):
        with tempfile.TemporaryDirectory() as td:
            def run(*args):
                return subprocess.run([sys.executable, "-B", ROOT / "tools/inject.py", *args],
                                      capture_output=True, text=True)
            self.assertEqual(run("--libraries").stdout, "libcoral-display.dylib\n")
            self.assertEqual(run("--lock", "--libraries").stdout.split(),
                             ["libcoral-display.dylib", "libcoral-edr.dylib", "libcoral-poster.dylib",
                              "libcoral-wallpaper.dylib"])
            self.assertEqual(run("--lock", "--initializers", "libcoral-edr.dylib").stdout, "_coral_edr_start\n")
            self.assertTrue(run("--initializers", "libcoral-edr.dylib").returncode)
            out = Path(td) / "inject.h"
            self.assertEqual(run("--lock", "--header", out).returncode, 0)
            self.assertTrue(run("--lock", "--header", out).returncode)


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

    def test_edr(self):
        self.check("tests/edr.c", "backboardd", ("", "NO_LIBRARY", "NO_SYMBOL", "OTHER_PROGRAM"))


if __name__ == "__main__":
    unittest.main()
