"""Host tests of the sensor retries and the guard. No lab inputs needed."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class SensorTest(unittest.TestCase):
    def run_model(self, name, *extra):
        with tempfile.TemporaryDirectory() as td:
            # The arbiter is modelled in the test itself.
            (Path(td) / "spmi.h").write_text("#pragma once\n")
            exe = Path(td) / name
            subprocess.run(["clang", "-std=c11", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=all", f"-I{td}", "-DCORAL_DSU=1",
                            *extra, f"tests/{name}.c", "-o", exe], cwd=ROOT, check=True)
            subprocess.run([exe], check=True)

    def test_retries_and_guard(self):
        self.run_model("sensors")

    def test_thermal_policy(self):
        for name in ("osm", "l3", "cache", "bypass", "lmh", "governor"):
            with self.subTest(name=name):
                self.run_model(name)


if __name__ == "__main__":
    unittest.main()
