"""Exercise the block format with synthetic APFS containers and no device access."""
import io
import random
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from ios_sparse import assemble
from packed_blocks import (BLOCK, HEADER, INDEX, LENGTH, MAGIC, GROUP_MAGIC, DEFLATE_MAGIC,
                           ZSTD_MAGIC, SHARED, Codec, ZstdCodec, PackedBase, write_records,
                           check_records, inflate_group, smaller_groups)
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
                            *flags, ROOT / "tests/packed.c", "-llz4", "-lz", "-o", exe], check=True)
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

    def test_grouped_incremental_and_missing_pages(self):
        raw = b"".join(bytes([i]) * BLOCK for i in range(48))
        def build(numbers, prior=None, grouped=False):
            image = io.BytesIO()
            table, size = write_records(image, io.BytesIO(raw), 48, numbers, len(raw),
                                        base=prior, grouped=grouped)
            image.write(bytes(-image.tell() % 16384))
            image.seek(0)
            check_records(image, io.BytesIO(raw), table, numbers, size)
            return PackedBase(image, 0, 48)

        old = build(list(range(15)))
        partial = build([i for i in range(48) if i != 31], old, True)
        self.assertEqual(partial.stream.getvalue()[:16], GROUP_MAGIC)
        self.assertEqual(list(partial.slots[:16]), [SHARED + 1] * 16)
        self.assertTrue(all(0 < x < SHARED for x in partial.slots[16:31]))
        self.assertEqual(partial.slots[31], 0)
        final = build(list(range(48)), partial)
        self.assertTrue(all(x & SHARED for x in final.slots))
        self.assertEqual(len(set(final.slots)), 3)
        self.assertEqual(final.stream.getvalue(), build(list(range(48)), grouped=True).stream.getvalue())
        for invalid in (1, SHARED, SHARED | 2, 0xffffffff):
            damaged = bytearray(final.stream.getvalue())
            INDEX.pack_into(damaged, BLOCK + 4, invalid)
            with self.assertRaises(ValueError):
                PackedBase(io.BytesIO(damaged), 0, 48)

    def test_deflate_migration_and_fallback(self):
        rng = random.Random(24)
        raw = bytes(16 * BLOCK) + rng.randbytes(16 * BLOCK) + b"A" * (16 * BLOCK)
        def build(numbers, base=None, **options):
            image = io.BytesIO()
            table, size = write_records(image, io.BytesIO(raw), 48, numbers, len(raw),
                                        base=base, **options)
            image.write(bytes(-image.tell() % 16384))
            image.seek(0)
            check_records(image, io.BytesIO(raw), table, numbers, size)
            return PackedBase(image, 0, 48)
        old = build(range(43), grouped=True)
        self.assertTrue(old.slots[0] & SHARED)
        disk = build(range(47), old, deflate=True)
        self.assertEqual(disk.stream.getvalue()[:16], DEFLATE_MAGIC)
        self.assertTrue(disk.slots[0] & SHARED)
        self.assertTrue(all(0 < i < SHARED for i in disk.slots[16:47]))
        self.assertFalse(disk.slots[47])
        final = build(range(48), disk)
        self.assertTrue(final.deflate and final.slots[47] & SHARED)
        self.assertEqual(final.stream.getvalue(), build(range(48), deflate=True).stream.getvalue())

    def test_zstd_frame_boundaries(self):
        codec = ZstdCodec()
        raw = bytes(16 * BLOCK)
        encoded = codec.encode(raw)
        self.assertEqual(codec.read(encoded), raw)
        self.assertLess(len(encoded) + 2, 3 * 16)
        with self.assertRaises(ValueError):
            codec.encode(raw[:-1])
        for bad in (b"", encoded[:-1], encoded + b"\0", encoded * 2, raw,
                    encoded[:-1] + bytes([encoded[-1] ^ 1]),
                    encoded[:4] + bytes([encoded[4] ^ 4]) + encoded[5:-4],
                    encoded[:4] + bytes([encoded[4] ^ 32]) + encoded[5:],
                    encoded[:5] + b"\x01" + encoded[6:]):
            with self.assertRaises(ValueError):
                codec.read(bad)
        self.assertEqual(codec.read(encoded), raw)

    def test_zstd_repack_and_partial_group(self):
        raw = bytes(16 * BLOCK) + random.Random(26).randbytes(16 * BLOCK) + self.noisy * 16
        def build(order, base=None, source=raw, **options):
            image = io.BytesIO()
            table, size = write_records(image, io.BytesIO(source), 48, order, len(raw),
                                        base=base, **options)
            image.write(bytes(-image.tell() % 16384))
            image.seek(0)
            check_records(image, io.BytesIO(source), table, order, size)
            return PackedBase(image, 0, 48)
        with self.assertRaises(ValueError):
            build(range(16), zstd=True, deflate=True)
        for options in (dict(grouped=True), dict(deflate=True)):
            old = build(range(32), **options)
            old_bad = build(range(32), **options)
            with self.assertRaisesRegex(ValueError, "differs from input"):
                build(range(47), old_bad, b"B" + raw[1:], zstd=True)
            packed = build(range(47), old, zstd=True)
            self.assertEqual(packed.stream.getvalue()[:16], ZSTD_MAGIC)
            self.assertTrue(packed.zstd and packed.slots[0] & SHARED)
            self.assertTrue(all(0 < i < SHARED for i in packed.slots[16:47]))
            self.assertFalse(packed.slots[47])
            self.assertEqual(smaller_groups(io.BytesIO(raw), packed, []), {47})
            final = build(range(48), packed)
            self.assertEqual(final.stream.getvalue(), build(range(48), zstd=True).stream.getvalue())
        zeros = build(range(16), zstd=True)
        self.assertEqual(zeros.slots.count(0), 32)
        with self.assertRaises(ValueError):
            build(range(16), zeros, deflate=True)

    def test_smaller_groups_preserve_source_and_skip_expensive_holes(self):
        noisy = random.Random(911).randbytes(16 * BLOCK)
        raw = self.noisy * 16 + noisy + bytes(32 * BLOCK) + self.plain
        numbers = [*range(15), *range(16, 31), *range(32, 47), 48, 64]
        def build(ordered, base=None):
            out = io.BytesIO()
            table, size = write_records(out, io.BytesIO(raw), 65, ordered, len(raw),
                                        deflate=True, base=base)
            out.write(bytes(-out.tell() % 16384))
            out.seek(0)
            check_records(out, io.BytesIO(raw), table, ordered, size)
            return PackedBase(out, 0, 65)
        old = build(numbers)
        position = old.stream.tell()
        self.assertEqual(smaller_groups(io.BytesIO(raw), old, [32]), {15})
        self.assertEqual(smaller_groups(io.BytesIO(raw), old, []), {15, 47})
        self.assertEqual(old.stream.tell(), position)
        new = build(sorted(numbers + [15]), old)
        self.assertLess(new.end, old.end)
        self.assertTrue(new.slots[15] & SHARED)
        self.assertEqual(new.slots[31], 0)
        self.assertEqual(new.slots[47], 0)
        self.assertEqual(new.slots[63], 0)
        self.assertEqual(smaller_groups(io.BytesIO(raw), new, [32]), set())
        with self.assertRaises(ValueError):
            smaller_groups(io.BytesIO(raw), None, [])
        with self.assertRaises(ValueError):
            smaller_groups(io.BytesIO(b""), new, [])
        self.assertEqual(new.stream.tell(), new.start)

    def test_one_exact_group_per_stream(self):
        raw = b"A" * (16 * BLOCK)
        stream = zlib.compress(raw)
        self.assertEqual(inflate_group(stream), raw)
        for invalid in (stream[:-1], stream + b"X", stream + stream,
                        zlib.compress(raw[:-1]), zlib.compress(raw + b"X"), b"invalid"):
            with self.assertRaises(ValueError):
                inflate_group(invalid)

    def test_grouped_raw_fallback(self):
        raw = random.Random(46).randbytes(16 * BLOCK)
        image = io.BytesIO()
        table, size = write_records(image, io.BytesIO(raw), 16, range(16),
                                    16 * (BLOCK + 2), grouped=True)
        self.assertFalse(any(entry & SHARED for entry in struct.unpack_from("<16I", table, BLOCK)))
        image.seek(0)
        check_records(image, io.BytesIO(raw), table, range(16), size)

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
