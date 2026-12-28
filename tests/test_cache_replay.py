"""Offline cache checks against independent byte slices and known collisions."""
import hashlib
import io
from pathlib import Path
import random
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import cache_replay as cr


def event(start, length=8, dev=1):
    return (f"virtio_blk_handle_read vdev 0x{dev:x} req 0x2 sector {start} "
            f"nsectors {length}\n")


class CacheReplayTest(unittest.TestCase):
    def test_order_and_disk_selection(self):
        events = [event(0, dev=2), event(127, 2), event(0), event(127, 2), event(256)]
        requests = cr.workload(events, [0, 16, 32], 48)
        self.assertEqual(requests, [(65024, 66048), (0, 4096), (65024, 66048), (131072, 135168)])
        self.assertEqual(cr.replay(requests, 64, 1)[0], (10240, 6, 3, 3, 0))
        for extra in ([event(128, dev=2), event(256, dev=2)], [event(19, 0)],
                      [event(384)], [event(33).replace("read", "write")]):
            with self.assertRaises(ValueError):
                cr.workload(events + extra, [0, 16, 32], 48)
        with self.assertRaises(ValueError):
            cr.workload(events[:-1], [0, 16, 32], 48)

    def test_alias_and_lru(self):
        for stride in (63, 64, 65):
            workload = [(g * cr.CHUNK, (g + 1) * cr.CHUNK) for i in range(32)
                        for _ in range(4) for g in (i, i + stride)]
            self.assertEqual(cr.replay(workload, 64, 1)[0][3], 256 if stride == 64 else 64)
            self.assertEqual(cr.replay(workload, 64, 4)[0][3], 64)
        # LRU refreshes the hit on group 0 before the fifth fill.
        workload = [(g * cr.CHUNK, g * cr.CHUNK + 1) for g in (0, 1, 2, 3, 0, 4, 0, 1)]
        self.assertEqual(cr.replay(workload, 4, 4)[0][3], 6)
        for geometry in ((3, 2), (2, 4), (0, 0)):
            with self.assertRaises(ValueError):
                cr.replay(workload, *geometry)

    def test_payload_integrity(self):
        rng = random.Random(65)
        source = rng.randbytes(70 * cr.CHUNK)
        disk = io.BytesIO(source)
        pages = len(source) // cr.BLOCK
        index = cr.digest_index(disk, pages, hashlib.sha256(source).hexdigest())
        reads = [(start, min(len(source), start + rng.randrange(1, cr.CHUNK * 3)))
                 for start in (rng.randrange(len(source)) for _ in range(166))]
        expected = hashlib.sha256(b"".join(source[a:b] for a, b in reads)).digest()
        for ways in (1, 4, 8):
            counts, checksum = cr.replay(reads, 16, ways, disk, index)
            self.assertEqual(checksum, expected)
            self.assertEqual(cr.replay(reads, 16, ways), (counts, None))
        for broken in (b"\x00" * len(source), source[:100]):
            with self.assertRaises(ValueError):
                cr.replay([(0, 512)], 64, 1, io.BytesIO(broken), index)
        with self.assertRaises(ValueError):
            cr.digest_index(disk, pages, "bad")


if __name__ == "__main__":
    unittest.main()
