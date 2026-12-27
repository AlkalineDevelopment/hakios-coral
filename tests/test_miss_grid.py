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

    def photo(self, blocks):
        image = bytearray([220]) * (self.width * self.height)
        for slot in range(60):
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

    def test_fail_closed(self):
        image = self.photo(self.ids)
        for y in range(5, 10):
            image[320 * y + 5:320 * y + 10] = bytes([210]) * 5
        for bad in (image, image[:-1], self.photo(self.ids[:6]), self.photo(self.ids[::-1]),
                    self.photo(self.ids[:8] + [1]), bytes(len(image))):
            with self.assertRaises(ValueError):
                self.decode(bad)
