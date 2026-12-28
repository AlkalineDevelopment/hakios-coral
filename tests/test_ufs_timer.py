"""The host C model cannot catch an assembler dropping a timer read."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from ufs_timer import ARM, REQUIRED, check, check_provider


class TimerTest(unittest.TestCase):
    def test_ordered_counter_reads(self):
        output = "".join(f"1230 <{name}>:\n" + "".join(
            f"{0x1230+i*8:x}: isb\n{0x1234+i*8:x}: mrs\tx11, CNTVCT_EL0\n"
            for i in range(n)) for name, n in REQUIRED.items())
        self.assertEqual(check(output), sum(REQUIRED.values()))
        for bad in ["", output.replace("mrs\tx11, CNTVCT_EL0", "sub x11, x11, x9", 1),
                    output.replace("1234:", "1238:", 1), output.replace("_dsu_matches", "_other"),
                    output.replace("CNTVCT_EL0", "CNTFRQ_EL0", 1), output.rstrip().rsplit("\n", 1)[0]]:
            with self.assertRaises(ValueError):
                check(bad)

    def test_linked_provider(self):
        def body(name, operations):
            return f"100 <{name}>:\n" + "".join(f"104: {op}\n" for op in operations)

        join = body("_coral_cpu_join", ["mrs x12, ID_AA64ISAR0_EL1"])
        calls = ["_coral_sha2_mask", "_SHA256_Final", "_memcmp", "_ccdigest_update", "_memcmp"]
        matcher = body("_dsu_matches", [f"bl 0x100 <{name}>" for name in calls])
        readers = "".join(body(r, ["bl 0x100 <_dsu_matches>"]) for r in ("_dsu_fill", "_dsu_strategy"))
        vectors = ["v0, v1, v2, v3", "v4, v5, v6, v7", "v16, v17, v18, v19", "v20, v21, v22, v23", "v24"]
        ops = [f"st1.4s {{ {g} }}, [x4], #64" for g in vectors]
        ops.extend(["sha256h.4s", "sha256su0.4s", "sha256h2.4s", "sha256su1.4s"])
        ops.extend(f"ld1.4s {{ {g} }}, [sp], #64" for g in vectors)
        output = join + matcher + readers + body(ARM, ops)
        check_provider(output)
        for missing in ["ID_AA64ISAR0_EL1", "_dsu_fill", "_dsu_strategy", "bl 0x100 <_dsu_matches>",
                        *calls, "sha256h.", "sha256h2.", "sha256su0", "sha256su1", "v24", "ld1.4s", ARM]:
            with self.subTest(missing=missing), self.assertRaises(ValueError):
                check_provider(output.replace(missing, "_other", 1))
