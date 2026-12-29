"""Host-only synthetic Android 13 metadata and UFS command tests."""
import hashlib
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
PAGES = 3_776_000


def fixture(case):
    g = bytearray(64)
    struct.pack_into("<II32xIII", g, 0, 0x616C4467, 52, 262144, 1, 4096)
    g[8:40] = hashlib.sha256(g[:52]).digest()
    h = bytearray(256)
    t = bytearray()
    for name in (b"system_gsi", b"userdata_gsi"):
        t.extend(struct.pack("<36sIIII", name, 1, 0 if name == b"system_gsi" else 2,
                             2 if name == b"system_gsi" else 1, 0))
    for start, n in ((5000, 7), (7000, PAGES - 7), (5000000, 10)):
        t.extend(struct.pack("<QIQI", n * 8, 0, start * 8, 0))
    t.extend(struct.pack("<36sIQ", b"default", 0, 0))
    t.extend(struct.pack("<QIIQ36sI", 2048, 1048576, 0, 28727291 * 4096, b"userdata", 0))
    struct.pack_into("<IHHI32xI", h, 0, 0x414C5030, 10, 2, 256, len(t))
    for i, desc in enumerate(((0, 2, 52), (104, 3, 24), (176, 1, 48), (224, 1, 64))):
        struct.pack_into("<III", h, 80 + i*12, *desc)
    want = {
        "good": 0, "geometry": 100, "version": 1, "length": 2, "crc": 2, "digest": 3,
        "offset": 4, "width": 4, "size": 6, "duplicate": 7, "other": 8,
        "unbounded": 9, "writable": 9, "type": 10, "alias": 11, "short": 12,
        "unaligned": 10, "wrap": 10, "source": 10, "empty": 10, "overflow": 10,
    }[case]
    if case == "geometry":
        g[24] ^= 1
    elif case == "version":
        h[4] = 9
    elif case == "length":
        struct.pack_into("<I", h, 44, 0xffffffff)
    elif case == "offset":
        struct.pack_into("<I", h, 92, 0xffffffff)
    elif case == "width":
        h[100] = 23
    elif case == "size":
        t[240] ^= 1
    elif case == "duplicate":
        t[52:88] = t[:36]
    elif case == "other":
        t[0] ^= 1
    elif case == "unbounded":
        struct.pack_into("<I", t, 40, 0xffffffff)
    elif case == "writable":
        t[36] = 0
    elif case == "type":
        t[112] = 1
    elif case == "alias":
        struct.pack_into("<Q", t, 140, 5006 * 8)
    elif case == "short":
        struct.pack_into("<Q", t, 104, 6*8)
    elif case == "unaligned":
        t[116] |= 1
    elif case == "wrap":
        struct.pack_into("<Q", t, 116, 2**64-8)
    elif case == "source":
        t[124] = 1
    elif case == "empty":
        t[104] = 0
    elif case == "overflow":
        struct.pack_into("<Q", t, 104, 2**64-8)
    h[48:80] = hashlib.sha256(t).digest()
    if case == "digest":
        t[16] ^= 1
    h[12:44] = hashlib.sha256(h).digest()
    if case == "crc":
        h[12] ^= 1
    return bytes([want]) + (g+h+t).ljust(4096, b"\0")


class DsuTest(unittest.TestCase):
    def test_ufs_view(self):
        with tempfile.TemporaryDirectory() as td:
            exe = Path(td) / "view"
            subprocess.run(["clang", "-Wall", "-Wextra", "-Werror", "-O1", "-std=c11",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            "tests/ufs_view.c", "-o", exe], cwd=ROOT, check=True)
            subprocess.run([exe], check=True)

    def test_parallel_read_model(self):
        with tempfile.TemporaryDirectory() as td:
            exe = Path(td) / "queue"
            cmd = ["clang", "-Wall", "-Wextra", "-Werror", "-O1", "-std=c11", "-g",
                   "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                   "-Idrivers", "-Iloader", "-DCORAL_UFS_DRIVER=1", "-DCORAL_DSU=1",
                   "loader/request.c", "loader/gpt.c", "tests/ufs_queue.c", "-o", exe]
            if sys.platform != "darwin":
                cmd.append("-lcrypto")
            # The Data profiles add the rewrite. The rest must not change.
            for profile in ([], ["-DCORAL_REWRITE"]):
                subprocess.run([*cmd, *profile], cwd=ROOT, check=True)
                subprocess.run([exe], check=True)

    def test_modem_partitions(self):
        with tempfile.TemporaryDirectory() as td:
            exe = Path(td) / "units"
            subprocess.run(["clang", "-Wall", "-Wextra", "-Werror", "-O1", "-std=c11", "-g", "-Wno-unused-function",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            "-Idrivers", "-Iloader", "-DCORAL_UFS_DRIVER=1", "-DCORAL_DSU=1",
                            "loader/request.c", "loader/gpt.c", "tests/units.c", "-o", exe], cwd=ROOT, check=True)
            subprocess.run([exe], check=True)

    def test_lane_change(self):
        with tempfile.TemporaryDirectory() as td:
            exe = Path(td) / "link"
            subprocess.run(["clang", "-Wall", "-Wextra", "-Werror", "-O1", "-std=c11", "-g",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            "-Idrivers", "-Iloader", "-DCORAL_UFS_DRIVER=1", "-DCORAL_DSU=1",
                            "loader/request.c", "loader/gpt.c", "tests/ufs_link.c", "-o", exe],
                           cwd=ROOT, check=True)
            subprocess.run([exe], check=True)

    @unittest.skipUnless(sys.platform == "darwin", "CommonCrypto model")
    def test_data_disk_waits(self):
        with tempfile.TemporaryDirectory() as td:
            exe = Path(td) / "data"
            # The template is private. Only its two declarations matter here.
            (Path(td) / "coral_var_image.h").write_text(
                "static const struct { unsigned page,count,offset; } coral_var_seed[]={{0,1,0}};\n"
                "static const uint8_t coral_var_image[4096];\n")
            subprocess.run(["clang", "-Wall", "-Wextra", "-Werror", "-O1", "-std=gnu11", "-g",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            "-Idrivers", "-Iloader", f"-I{td}", "-DCORAL_UFS_DRIVER=1",
                            "-DCORAL_DSU=1", "loader/request.c", "loader/gpt.c",
                            "tests/ufs_data.c", "-o", exe], cwd=ROOT, check=True)
            subprocess.run([exe], check=True)

    def test_read_only_mapping_and_commands(self):
        with tempfile.TemporaryDirectory() as td:
            exe = Path(td) / "test"
            cmd = ["clang", "-Wall", "-Wextra", "-Werror", "-O1", "-std=c11", "-g",
                   "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                   "-Idrivers", "-Iloader", "-DCORAL_UFS_DRIVER=1", "-DCORAL_DSU=1",
                   "loader/request.c", "tests/dsu.c", "-o", exe]
            if sys.platform != "darwin":
                cmd.append("-lcrypto")
            subprocess.run(cmd, cwd=ROOT, check=True)
            cases = ("good geometry version length crc digest offset width size duplicate other "
                     "unbounded writable type alias short unaligned wrap source empty overflow").split()
            subprocess.run([exe], input=b"".join(map(fixture, cases)), check=True)


if __name__ == "__main__":
    unittest.main()
