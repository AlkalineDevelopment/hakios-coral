#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Negative and positive checks for the eight-worker reference serial log."""
import contextlib
import io
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from boot_xnu import CHECKS, verify_serial


class LoadChecks(unittest.TestCase):
    def setUp(self):
        self.log = "\n".join([
            *CHECKS, "CORAL SMP target=8 joined=255 aff1=1 active=8 mismatch=0",
            "CORAL CPU=8 MiB=5119", "CORAL CHILD EXEC pid=2 parent=1", "CORAL WAIT pid=2 exit=0",
            *(f"CORAL worker={i} cpus={1<<i}" for i in range(8)),
            "CORAL LOAD workers=8 observed=255 pages=131072 bad=0 error=0 PASS", "",
        ])

    def test_dispatch(self):
        with contextlib.redirect_stdout(io.StringIO()):
            verify_serial(self.log, 5120, 8, True)

    def test_reject(self):
        for original, change in (
            ("worker=7 cpus=128", "worker=7 cpus=64"),
            ("worker=7 cpus=128", "worker=7 cpus=256"),
            ("worker=7 cpus=128", "worker=7 cpus=0"),
            ("worker=7 cpus=128", "worker=6 cpus=128"),
            ("worker=7 cpus=128", ""),
            ("bad=0", "bad=1"), ("131072", "131071"), ("observed=255", "observed=15"),
            ("mismatch=0", "mismatch=1"), ("active=8", "active=4"), ("joined=255", "joined=15"),
            ("MiB=5119", "MiB=2815"), ("exit=0", "exit=1"),
        ):
            with self.subTest(change=change), self.assertRaises(ValueError), \
                    contextlib.redirect_stdout(io.StringIO()):
                verify_serial(self.log.replace(original, change), 5120, 8, True)


if __name__ == "__main__":
    unittest.main()
