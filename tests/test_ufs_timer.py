"""The host C model cannot catch an assembler dropping a timer read."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from ufs_timer import REQUIRED, check


class TimerTest(unittest.TestCase):
    def test_ordered_counter_reads(self):
        output = "".join(f"1230 <{name}>:\n" + "".join(
            f"{0x1230+i*8:x}: isb\n{0x1234+i*8:x}: mrs\tx11, CNTVCT_EL0\n"
            for i in range(n)) for name, n in REQUIRED.items())
        self.assertEqual(check(output), sum(REQUIRED.values()))
        for bad in ["", output.replace("mrs\tx11, CNTVCT_EL0", "sub x11, x11, x9", 1),
                    output.replace("1234:", "1238:", 1), output.replace("_dsu_fill", "_other"),
                    output.replace("CNTVCT_EL0", "CNTFRQ_EL0", 1), output.rstrip().rsplit("\n", 1)[0]]:
            with self.assertRaises(ValueError):
                check(bad)
