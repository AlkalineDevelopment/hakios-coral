#!/usr/bin/env python3
"""Host tests for the same C request and GPT code as the temporary image."""

import struct
import subprocess
import tempfile
import unittest
from pathlib import Path

import disk

ROOT = Path(__file__).resolve().parents[1]
FLAGS = [
    "clang",
    "-std=gnu11",
    "-O1",
    "-g",
    "-Wall",
    "-Wextra",
    "-Werror",
    "-fsanitize=address,undefined",
    "-fno-sanitize-recover=all",
]
FAIL_HEADER = (0,) * 8
FAIL_TABLE = (1,) + (0,) * 7
OK = (1, 1, 15, 15, 0, 16384, 2381824, 28727291)


class StorageTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        wd = tempfile.TemporaryDirectory()
        cls.addClassCleanup(wd.cleanup)
        cls.gpt = Path(wd.name) / "gpt"
        cls.requests = Path(wd.name) / "requests"
        for program, source, test in (
            (cls.gpt, "gpt", "partitions"),
            (cls.requests, "request", "requests"),
        ):
            subprocess.run(
                [*FLAGS, f"loader/{source}.c", f"tests/{test}.c", "-o", program],
                check=True,
                cwd=ROOT,
            )

    def test_coral_port(self):
        h, t = disk.build("short")
        last = 0x01DC37FF
        struct.pack_into("<Q", h, 32, last)
        struct.pack_into("<Q", h, 48, last - 5)
        disk.header_crc(h)
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "port"
            flags = [*FLAGS, "-Iloader", "-Idrivers", "-DCORAL_UFS_DRIVER=1"]
            subprocess.run([*flags, "loader/request.c", "tests/requests.c", "-o", exe],
                           cwd=ROOT, check=True)
            subprocess.run([exe], check=True)
            subprocess.run([*flags, "loader/request.c", "loader/gpt.c",
                            "tests/ufs_port.c", "-o", exe], cwd=ROOT, check=True)
            for gap in (1, 2, 3, 4, 0, 5, -1, None):
                back = bytearray(h)
                struct.pack_into("<QQ", back, 24, last, 1)
                struct.pack_into("<Q", back, 72, last - (4 if gap is None else gap))
                if gap is None:
                    back[56] ^= 1
                disk.header_crc(back)
                subprocess.run([exe], input=h + t[:4096] + back, check=True)

    def test_requests(self):
        subprocess.run([self.requests], check=True)

    def compare(self, cases):
        buf = bytearray()
        expected = []
        for h, t, result, last, n in cases:
            self.assertEqual((len(h), len(t)), (4096, 16384))
            buf += struct.pack("<II", last, n) + h + t
            expected.append(result)
        lines = subprocess.check_output([self.gpt], input=buf).splitlines()
        self.assertEqual(len(lines), len(expected))
        for k, line in enumerate(lines):
            self.assertEqual(
                tuple(map(int, line.split())), expected[k], msg=f"case {k}"
            )

    def test_baseline(self):
        cases = []
        for scenario, result in (
            ("ok", OK),
            ("header", FAIL_HEADER),
            ("wrong_lba", FAIL_HEADER),
            ("entries", FAIL_TABLE),
            ("different", (1, 1, 15, 14, 1, 16384, 2381824, 28727290)),
        ):
            cases.append((*disk.build(scenario), result, disk.LAST, 16384))
        self.compare(cases)

    def test_header(self):
        cases = []
        for offset, fmt, values in [
            (0, "Q", (0,)),
            (8, "I", (0, 0x10001)),
            (12, "I", (0, 91, 93, 0xFFFFFFFF)),
            (20, "I", (1,)),
            (24, "Q", (0, 2)),
            (32, "Q", (disk.LAST + 1, 1 << 32)),
            (40, "Q", (0, 5, disk.LAST)),
            (48, "Q", (5, disk.LAST - 4, 1 << 40)),
            (72, "Q", (0, 1, 3, 1 << 40)),
            (80, "I", (0, 129, 0xFFFFFFFF)),
            (84, "I", (0, 64, 256)),
        ]:
            for value in values:
                h, t = disk.build()
                struct.pack_into("<" + fmt, h, offset, value)
                disk.header_crc(h)
                cases.append((h, t, FAIL_HEADER, disk.LAST, len(t)))
        for last in (0, 11, 0xFFFFFFFF, disk.LAST - 1):
            cases.append((*disk.build(), FAIL_HEADER, last, 16384))
        self.compare(cases)

    def test_all_header_bits(self):
        h, t = disk.build()

        def cases():
            for pos in range(92 * 8):
                h[pos // 8] ^= 1 << (pos % 8)
                yield (h, t, FAIL_HEADER, disk.LAST, len(t))
                h[pos // 8] ^= 1 << (pos % 8)

        self.compare(cases())

    def test_table(self):
        def cases():
            h, t = disk.build()
            for length in (0, 1, 4096, 16383):
                yield h, t, FAIL_TABLE, disk.LAST, length
            for i in range(128):
                t[i * 128 + 119] ^= 1
                yield h, t, FAIL_TABLE, disk.LAST, len(t)
                t[i * 128 + 119] ^= 1
            for offset, val in [
                (32, 5),
                (40, 255),
                (40, disk.LAST - 4),
                (160, 257),
                (168, 1 << 32),
            ]:
                h, t = disk.build()
                struct.pack_into("<Q", t, offset, val)
                disk.table_crc(h, t)
                yield h, t, FAIL_TABLE, disk.LAST, len(t)
            for guid in (bytes(16), t[16:32]):
                h, t = disk.build()
                t[144:160] = guid
                disk.table_crc(h, t)
                yield h, t, FAIL_TABLE, disk.LAST, len(t)
            for idx in (57, 58, 62, 63):
                h, t = disk.build()
                t[idx] ^= 1
                disk.table_crc(h, t)
                yield h, t, (1, 1, 15, 14, 1, *OK[-3:]), disk.LAST, len(t)
            for count in (15, 16, 31, 32, 33, 64, 65, 96, 97, 127, 128):
                h, t = disk.build()
                struct.pack_into("<I", h, 80, count)
                disk.table_crc(h, t)
                yield h, t, OK, disk.LAST, count * 128
                yield h, t, FAIL_TABLE, disk.LAST, count * 128 - 1

        self.compare(cases())


if __name__ == "__main__":
    unittest.main()
