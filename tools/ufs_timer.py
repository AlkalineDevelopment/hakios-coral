"""Audit the linked Pixel UFS timers and the guarded XNU digest provider."""
import re
import subprocess
import sys

# Minimum number of samples in each body with the pinned release compiler.
# The sweep can be unrolled. Both read paths share the timed matcher.
REQUIRED = {"_coral_transfer": 3, "_coral_queue_read": 3, "_dsu_register": 2,
            "_dsu_matches": 2, "_dsu_strategy": 2}
READERS = ("_dsu_fill", "_dsu_strategy")
ARM = "_AccelerateCrypto_SHA256_compress"
SYMBOLS = tuple(dict.fromkeys((*REQUIRED, *READERS, "_coral_cpu_join", ARM)))


def check_provider(output):
    bodies = dict(re.findall(r"(?ms)^[\da-f]+ <(\w+)>:\n(.*?)(?=^[\da-f]+ <|\Z)", output))
    for reader in READERS:
        if not re.search(r"\bbl\s+0x[\da-f]+ <_dsu_matches>", bodies.get(reader, "")):
            raise ValueError(f"{reader}: no timed digest check")
    if not re.search(r"\bmrs\s+x\d+,\s*ID_AA64ISAR0_EL1\b", bodies.get("_coral_cpu_join", ""), re.I):
        raise ValueError("Missing per-CPU SHA2 feature check")
    calls = re.findall(r"\bbl\s+0x[\da-f]+ <(\w+)>", bodies.get("_dsu_matches", ""))
    if calls.count("_memcmp") < 2 or not {"_coral_sha2_mask", "_SHA256_Final", "_ccdigest_update"} <= set(calls):
        raise ValueError("Missing provider, CPU mask or digest comparison")
    asm = bodies.get(ARM, "")
    for op in ("sha256h", "sha256h2", "sha256su0", "sha256su1"):
        if not re.search(rf"\b{op}\b", asm):
            raise ValueError(f"{ARM}: missing {op}")
    # The kernel form of this assembly saves every vector register it
    # clobbers. The user form may compute the right digest but corrupt state.
    for op, base in (("st1", "x4"), ("ld1", "sp")):
        groups = re.findall(rf"\b{op}\.4s\s+\{{([^}}]+)\}},\s*\[{base}\]", asm)
        if [int(r) for g in groups for r in re.findall(r"v(\d+)", g)] != [*range(8), *range(16, 25)]:
            raise ValueError(f"{ARM}: incomplete kernel vector {op}")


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
                                   "--disassemble-symbols=" + ",".join(SYMBOLS), sys.argv[1]], text=True)
    check_provider(text)
    print("PASS both UFS read paths, SHA2 feature probe, providers and kernel vector saves")
    print(f"PASS {check(text)} ordered UFS counter reads in linked XNU")
