"""Exercise the block format with synthetic APFS containers and no device access."""
import io
import random
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from ios_sparse import assemble
from packed_blocks import BLOCK, HEADER, INDEX, LENGTH, MAGIC, Codec, write_records, check_records
from resident import STAGE, describe


class PackedDisk(unittest.TestCase):
    def test_onboard_reader(self):
        with tempfile.TemporaryDirectory() as work:
            flags = []
            if sys.platform == "darwin":
                prefix = subprocess.check_output(["brew", "--prefix", "lz4"], text=True).strip()
                flags = [f"-I{prefix}/include", f"-L{prefix}/lib"]
            exe = Path(work) / "check"
            subprocess.run(["clang", "-std=c11", "-O1", "-Wall", "-Wextra", "-Werror",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            *flags, ROOT / "tests/packed.c", "-llz4", "-o", exe], check=True)
            subprocess.run([exe], check=True)

    def setUp(self):
        self.plain = bytes(BLOCK)
        self.noisy = random.Random(20261227).randbytes(BLOCK)
        self.source = io.BytesIO(self.plain + b"A" * BLOCK + self.noisy)

    def test_two_codecs_and_omitted_middle(self):
        image = io.BytesIO()
        table, size = write_records(image, self.source, 3, [0, 2], 2 * BLOCK)
        self.assertEqual(HEADER.unpack_from(table),
                         (MAGIC, BLOCK, 3, 2, BLOCK, len(table), size))
        first, missing, third = struct.unpack_from("<3I", table, BLOCK)
        self.assertEqual((first, missing), (1, 0))
        data = image.getvalue()[len(table):]
        self.assertEqual(third, 3 + LENGTH.unpack_from(data)[0])
        self.assertEqual(LENGTH.unpack_from(data, third - 1)[0], BLOCK)
        image.seek(0)
        check_records(image, self.source, table, [0, 2], size)
        for invalid in (image.getvalue()[:-1], image.getvalue()[:-1] + bytes([self.noisy[-1] ^ 1]),
                        bytes(len(table)) + data, table + b"\0\0" + data[2:]):
            with self.assertRaises(ValueError):
                check_records(io.BytesIO(invalid), self.source, table, [0, 2], size)

    def test_encoding_rejects_invalid_pages_and_extents(self):
        codec = Codec()
        for length in (0, BLOCK - 1, BLOCK + 1):
            with self.assertRaises(ValueError):
                codec.encode(bytes(length))
        for invalid in (b"", b"\x01", bytes(BLOCK + 1)):
            with self.assertRaises(ValueError):
                codec.read(invalid)
        for blocks in ([], [0, 0], [2, 1], [-1], [3]):
            with self.assertRaises(ValueError):
                write_records(io.BytesIO(), self.source, 3, blocks, 3 * BLOCK)
        with self.assertRaises(ValueError):
            write_records(io.BytesIO(), self.source, 3, [2], BLOCK + 1)

    def test_high_compression_uses_existing_decoder_and_bounds(self):
        other = Codec(high_compression=True)
        reader = Codec()
        for page in (self.plain, self.noisy, self.noisy[:1024] * 4):
            data = other.encode(page)
            self.assertEqual(reader.read(data), page)
        self.assertEqual(other.encode(self.noisy), self.noisy)
        image = io.BytesIO()
        table, size = write_records(image, self.source, 3, [0, 2], 2 * BLOCK, high_compression=True)
        self.assertEqual(INDEX.unpack_from(table, BLOCK + INDEX.size), (0,))
        image.seek(0)
        check_records(image, self.source, table, [0, 2], size)
        with self.assertRaises(ValueError):
            write_records(io.BytesIO(), self.source, 3, [0, 2], size - 1, high_compression=True)

    def test_end_to_end_image(self):
        with tempfile.TemporaryDirectory() as work:
            d = Path(work)
            source, stage, trace, image = (d / path for path in ("source", "stage", "trace", "image"))

            def container(count):
                block = bytearray(BLOCK)
                struct.pack_into("<4sIQ", block, 32, b"NXSB", BLOCK, count)
                return block + bytes((count - 1) * BLOCK)

            stage.write_bytes(container(STAGE // BLOCK))
            source.write_bytes(container(2) * 3)
            trace.write_text("".join(
                f"virtio_blk_handle_read vdev 0x1 req 0x2 sector {sector} nsectors 8\n"
                for sector in (0, 16, 32)))
            self.assertEqual(assemble(source, [trace], stage, image, resident=True, packed=True), 3)
            self.assertEqual(image.stat().st_size % 16384, 0)
            self.assertEqual(describe(image)[-64:-48], MAGIC)
            self.assertEqual(INDEX.unpack_from(image.read_bytes(), STAGE + BLOCK + 4), (0,))
            for n in (0, 8, 3 * (BLOCK + 2) + 1, 2**64 - 1):
                with image.open("r+b") as f:
                    f.seek(STAGE + HEADER.size - 8)
                    f.write(struct.pack("<Q", n))
                with self.assertRaises(ValueError):
                    describe(image)
            with self.assertRaises(ValueError):
                assemble(source, [trace], stage, image, packed=True)
            with self.assertRaises(ValueError):
                assemble(source, [trace], stage, image, high_compression=True)
            self.assertEqual(assemble(source, [trace], stage, image,
                                      resident=True, high_compression=True), 3)
            self.assertEqual(describe(image)[-64:-48], MAGIC)
            self.assertEqual(INDEX.unpack_from(image.read_bytes(), STAGE + BLOCK + 4), (0,))
            self.assertEqual(assemble(source, [trace], stage, image, resident=True, margin=1), 6)
            self.assertTrue(describe(image)[-64:].startswith(b"HAKIOSSPARSE1"))


if __name__ == "__main__":
    unittest.main()
