"""Exercise the VM-only APFS backing path on generated data."""
import struct
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from ios_sparse import assemble
from packed_blocks import BLOCK, INDEX, LENGTH, GROUP_MAGIC
from resident import STAGE, describe
from trace_disk import check_backing, gaps, prepare, read_set


def header(count):
    data = bytearray(BLOCK)
    struct.pack_into("<4sIQ", data, 32, b"NXSB", BLOCK, count)
    return data


def read(block):
    return f"virtio_blk_handle_read vdev 0x1 req 0x2 sector {block * 8} nsectors 8\n"


class ReadThrough(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        root = Path(tmp.name)
        self.source, self.stage, self.disk, self.image, self.serial, self.trace = (
            root / name for name in ("source", "stage", "disk", "image", "serial", "trace"))
        self.source.write_bytes((header(2) + bytes(BLOCK)) * 3)
        self.stage.write_bytes(header(STAGE // BLOCK) + bytes(STAGE - BLOCK))
        self.image.write_bytes(b"CORAL BACKING block=\0serial=3 coral_reset_after=5400 virtio_blk=1")
        self.inputs = (self.source, self.disk, self.image, self.serial, self.trace)
        self.lines = [read(i) for i in (0, 2, 4, 4, 5)]

    def test_host_reads_and_missing_blocks(self):
        seed = prepare(self.source, self.stage, self.disk)
        self.assertEqual(seed, 1)
        check_backing(*self.inputs)
        count, seen = read_set(self.lines, [0, 2, 4], 6)
        self.assertEqual((count, seen), (5, {0, 2, 4, 5}))
        self.assertEqual(gaps(self.disk, 6, seen | {seed}), seen)
        self.trace.write_text("".join(self.lines[:-1]))
        reference = self.source.parent / "reference"
        assemble(self.source, [self.trace], self.stage, reference, resident=True, packed=True)
        self.assertEqual(gaps(reference, 6, seen), {5})
        with self.assertRaises(ValueError):
            gaps(reference, 7, seen)

    def test_grouped_coverage_and_conversion(self):
        self.source.write_bytes((header(16) + bytes(15 * BLOCK)) * 3)
        self.trace.write_text("".join(read(i) for i in (0, 16, 32)))
        args = self.source, [self.trace], self.stage
        base = self.source.parent / "v2"
        assemble(*args, base, resident=True, packed=True, extra=range(15))
        self.serial.write_text("coral: missing APFS block 15\n")
        opts = dict(base=base, logs=[self.serial], grouped=True, resident=True)
        self.assertEqual(assemble(*args, self.disk, **opts), 18)
        self.assertEqual(describe(self.disk)[-64:-48], GROUP_MAGIC)
        self.assertEqual(gaps(self.disk, 48, set(range(17))), set())
        self.assertEqual(assemble(*args, self.disk, check_coverage=True, **opts), 18)
        self.serial.write_text("coral: missing APFS block 17\n")
        with self.assertRaises(ValueError):
            assemble(*args, self.disk, check_coverage=True, **opts)
        original = self.disk.read_bytes()
        with self.source.open("r+b") as s:
            s.seek(3 * BLOCK)
            s.write(b"different")
        with self.assertRaises(ValueError):
            assemble(*args, self.disk, extra=[15], **opts)
        self.assertEqual(self.disk.read_bytes(), original)

    def test_refuse_wrong_disk_or_log(self):
        prepare(self.source, self.stage, self.disk)
        for path in (self.source, self.stage):
            with self.assertRaises(ValueError):
                prepare(self.source, self.stage, path)
        with self.assertRaises(ValueError):
            check_backing(*self.inputs[:-1], self.source)
        self.serial.touch()
        with self.assertRaises(ValueError):
            check_backing(*self.inputs)
        self.serial.unlink()
        self.source.write_bytes(header(2) + b"A" * BLOCK + (header(2) + bytes(BLOCK)) * 2)
        with self.assertRaises(ValueError):
            check_backing(*self.inputs)
        self.image.write_bytes(b"serial=3 coral_reset_after=180")
        with self.assertRaises(ValueError):
            check_backing(*self.inputs)

    def test_preserve_coverage_when_trace_loses_reads(self):
        self.trace.write_text("".join(self.lines))
        assemble(self.source, [self.trace], self.stage, self.disk, extra=[1],
                 resident=True, high_compression=True)
        original = self.disk.read_bytes()
        self.trace.write_text("".join(self.lines[:-1]) + read(3))
        # Use the new stage, even when retaining all the earlier data pages.
        with self.stage.open("r+b") as f:
            f.seek(BLOCK)
            f.write(b"next")
        got = assemble(self.source, [self.trace], self.stage, self.image,
                       resident=True, high_compression=True, base=self.disk)
        self.assertEqual(got, 6)
        self.assertEqual(gaps(self.image, 6, range(6)), set())
        self.assertEqual(self.disk.read_bytes(), original)
        assemble(self.source, [self.trace], self.stage, self.serial, extra=[1, 5],
                 resident=True, high_compression=True)
        self.assertEqual(self.image.read_bytes(), self.serial.read_bytes())

    def test_gate_reads_again_after_packing(self):
        self.trace.write_text("".join(self.lines[:-1]))
        self.serial.write_bytes(b"coral: missing APFS block 1\r\n" * 2)
        second = self.source.parent / "second.log"
        second.write_bytes(b"CORAL TRACE seconds=3 events=3 sb=0 bb=0 misses=2 first=3\n")
        args = self.source, [self.trace], self.stage, self.disk
        opts = {"resident": True, "high_compression": True, "logs": [self.serial, second]}
        self.assertEqual(assemble(*args, **opts), 5)
        original = self.disk.read_bytes()
        opts["check_coverage"] = True
        self.assertEqual(assemble(*args, **opts), 5)
        with self.assertRaisesRegex(ValueError, "required pages absent"):
            assemble(*args, extra=[5], **opts)
        self.trace.write_text("".join(self.lines))
        with self.assertRaisesRegex(ValueError, "required pages absent"):
            assemble(*args, **opts)
        self.trace.write_text("".join(self.lines[:-1]))
        for msg in (b"5", b"6", b"bad"):
            second.write_bytes(b"coral: missing APFS block " + msg + b"\n")
            with self.assertRaises(ValueError):
                assemble(*args, **opts)
        for line in (b"coral: missing APFS block 2", b"CORAL TRACE seconds=9 misses=1 first=oops\n"):
            second.write_bytes(line)
            with self.assertRaisesRegex(ValueError, "Malformed"):
                assemble(*args, **opts)
        self.assertEqual(self.disk.read_bytes(), original)

    def test_reject_bad_base_without_replacing_output(self):
        self.trace.write_text("".join(self.lines))
        assemble(self.source, [self.trace], self.stage, self.disk, resident=True, packed=True)
        original = self.disk.read_bytes()
        output = self.image.read_bytes()

        def attempt(out, **kwargs):
            with self.assertRaises(ValueError):
                assemble(self.source, [self.trace], self.stage, out, resident=True,
                         base=self.disk, **kwargs)
            self.assertEqual(self.image.read_bytes(), output)

        attempt(self.image)
        attempt(self.disk, packed=True)
        self.assertEqual(self.disk.read_bytes(), original)
        for offset, data in ((STAGE, b"bad"), (STAGE + BLOCK, INDEX.pack(2)),
                             (STAGE + BLOCK + 6 * INDEX.size, LENGTH.pack(BLOCK + 1))):
            with self.subTest(offset=offset):
                self.disk.write_bytes(original[:offset] + data + original[offset + len(data):])
                attempt(self.image, packed=True)
        self.disk.write_bytes(original)
        # Same geometry, different source contents on a retained page absent from this trace.
        self.trace.write_text("".join(self.lines[:-1]))
        with self.source.open("r+b") as f:
            f.seek(5 * BLOCK)
            f.write(b"changed")
        attempt(self.image, high_compression=True)

    def test_refuse_bad_reads(self):
        for event in (read(6), read(0).replace("read", "write"), read(0).replace("0x1", "0x2"),
                      read(0).replace("sector 0", "sector 1"), read(0).replace("nsectors 8", "nsectors 1")):
            with self.subTest(event=event), self.assertRaises(ValueError):
                read_set(self.lines + [event], [0, 2, 4], 6)
        with self.assertRaises(ValueError):
            read_set(self.lines[1:], [0, 2, 4], 6)
