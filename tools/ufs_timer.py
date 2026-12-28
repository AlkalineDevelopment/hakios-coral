"""Verify the actual Darwin kernel emitted timer reads for the Pixel UFS driver."""
import re
import subprocess
import sys

# Minimum number of samples in each body with the pinned release compiler.
# The sweep can be unrolled and the hash check can also be inlined in strategy.
REQUIRED = {"_coral_transfer": 3, "_coral_queue_read": 3, "_dsu_register": 2,
            "_dsu_fill": 2, "_dsu_strategy": 2}


def check(output):
    counts = dict.fromkeys(REQUIRED, 0)
    name = pending = None
    for line in output.splitlines():
        symbol = re.fullmatch(r"[\da-f]+ <(\w+)>:", line.strip())
        if symbol:
            if pending is not None:
                raise ValueError(f"{name}: no tick after ISB")
            name = symbol[1]
            continue
        op = re.fullmatch(r"([\da-f]+):\s+(.+)", line.strip())
        if not op or name not in counts:
            continue
        address, insn = int(op[1], 16), op[2].lower()
        if pending is not None:
            if address != pending or not re.fullmatch(r"mrs\s+x\d+,\s*cntvct_el0", insn):
                raise ValueError(f"{name}: missing CNTVCT_EL0 after ISB at {pending - 4:x}")
            counts[name] += 1
            pending = None
        elif insn == "isb":
            pending = address + 4
    if pending is not None or any(counts[k] < n for k, n in REQUIRED.items()):
        raise ValueError(f"Incomplete UFS clock audit {counts}")
    return sum(counts.values())


if __name__ == "__main__":
    tool = ["xcrun"] if sys.platform == "darwin" else []
    text = subprocess.check_output(tool + ["llvm-objdump", "-d", "--no-show-raw-insn",
                                   "--disassemble-symbols=" + ",".join(REQUIRED), sys.argv[1]], text=True)
    print(f"PASS {check(text)} ordered UFS counter reads in linked XNU")
