"""Exercise the camera readout with synthetic page numbers, never phone photos."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from miss_grid import read_grid


class MissGrid(unittest.TestCase):
    width, height = 320, 160
    corners = (0, 0, 320, 0, 320, 160, 0, 160)
    ids = [0, 1, 3775999, 1234567, 3000000, 1048576] + list(range(700, 754))

    def photo(self, blocks, slots=60):
        image = bytearray([220]) * (self.width * 5 * (slots // 2 + 2))
        for slot in range(slots):
            word = 0
            if slot < len(blocks):
                value = blocks[slot] + 1
                word = value * 256 + (value + 17 * slot) % 251
            for k, char in enumerate(f"{word:030b}"):
                if char == "0":
                    x = 5 * (1 + 32 * (slot % 2) + k)
                    y = 5 * (1 + slot // 2)
                    for row in range(y, y + 5):
                        start = row * self.width + x
                        image[start:start + 5] = bytes([51]) * 5
        return image

    def decode(self, photo):
        return read_grid(photo, self.width, self.height, self.corners, self.ids[:6], 155)

    def test_full_or_partial(self):
        for count in (7, 25, 60):
            self.assertEqual(self.decode(self.photo(self.ids[:count])), self.ids[:count])

    def test_expanded_terminal_report(self):
        corners = (0, 0, 320, 0, 320, 310, 0, 310)
        ids = self.ids + list(range(800, 860))
        def decode(frame, slots=120):
            return read_grid(frame, 320, 310, corners, ids[:6], 155, slots=slots)
        for count in (61, 93, 120):
            frame = self.photo(ids[:count], 120)
            self.assertEqual(decode(frame), ids[:count])
        with self.assertRaises(ValueError):
            decode(frame, 90)
        with self.assertRaises(ValueError):
            decode(self.photo(self.ids, 120))
        with self.assertRaises(ValueError):
            decode(self.photo(ids[:-1] + [ids[0]], 120))

    def test_tilted_tall_grid(self):
        # Simulate a tilted panel. The bottom row is 12.5% wider than
        # the top. Invert that perspective for each synthetic camera pixel.
        ids = self.ids + list(range(800, 860))
        flat = self.photo(ids, 120)
        photo = bytearray(384 * 352)
        for y in range(330):
            factor = 1 + (y + .5) / (330 * 8)
            source_y = int((y + .5) * 310 * 1.125 / (330 * factor))
            for x in range(360):
                source_x = int(160 + (x + .5 - 180) / factor)
                if 0 <= source_x < 320:
                    photo[(10 + y) * 384 + 12 + x] = flat[320 * source_y + source_x]
        corners = (32, 10, 352, 10, 372, 340, 12, 340)
        self.assertEqual(read_grid(photo, 384, 352, corners, ids[:6], 155, slots=120), ids)
        with self.assertRaises(ValueError):
            read_grid(photo, 384, 352, (0,) * 8, ids[:6], 155, slots=120)

    def test_fail_closed(self):
        image = self.photo(self.ids)
        for y in range(5, 10):
            image[320 * y + 5:320 * y + 10] = bytes([210]) * 5
        for bad in (image, image[:-1], self.photo(self.ids[:6]), self.photo(self.ids[::-1]),
                    self.photo(self.ids[:8] + [1]), bytes(len(image))):
            with self.assertRaises(ValueError):
                self.decode(bad)
