"""Run the null pointer shader on Mesa's software renderer. Called by lab/metal.sh test."""
from pathlib import Path
import re
import subprocess
import sys
import tempfile


def value(word):
    return 3 * word + 7


def expected(thread):
    row = thread if thread & 1 else None
    last = row
    for i in range(thread):
        if i & 1:
            last = i
    return (1000 + thread if row is None else value(row),
            2000 + thread if last is None else value(last))


def main():
    assembler, runner, source = map(Path, sys.argv[1:])
    data = b"".join(value(i).to_bytes(4, "little") for i in range(16)).hex()
    with tempfile.TemporaryDirectory() as folder:
        module = Path(folder) / "null_phi.bc"
        subprocess.run([assembler, source, "-o", module], check=True)
        run = subprocess.run([runner, "--block", "8,1,1", "--buffer", "0@0=" + data, module], check=True,
                             text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    words = [int(x, 16) for x in re.findall(r"changed \[\s*\d+\] 0x[0-9a-f]+ -> 0x([0-9a-f]+)", run.stdout)]
    wanted = [word for thread in range(8) for word in expected(thread)]
    if words != wanted:
        raise SystemExit(f"{run.stdout}\nExpected {wanted}\nFound {words}")
    print("PASS null and loop-carried pointers on eight threads")


if __name__ == "__main__":
    main()
