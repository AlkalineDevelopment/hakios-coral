#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Read Coral's diagnostic page numbers from a private grayscale camera frame."""

import argparse
import sys


def read_grid(frame, width, height, corners, first_six, threshold, *, slots=60):
    """Corners are the outside edges, clockwise from top left in an upright photo."""
    if width <= 0 or height <= 0 or len(frame) != width * height:
        raise ValueError("Invalid grayscale frame size")
    if len(corners) != 8 or not 0 < threshold < 255 or len(first_six) != 6:
        raise ValueError("Expected four corners, six visible IDs and a brightness threshold")
    for x, y in zip(corners[::2], corners[1::2]):
        if not (0 <= x <= width and 0 <= y <= height):
            raise ValueError("Corner outside frame")
    if slots not in (60, 120):
        raise ValueError("Unexpected grid capacity")
    rows = slots // 2 + 2
    # On a tall grid a slightly tilted phone can move a middle row by a
    # whole cell. Project the unit square onto the observed quadrilateral.
    x0, y0, x1, y1, x2, y2, x3, y3 = corners
    dx1, dx2, dy1, dy2 = x1-x2, x3-x2, y1-y2, y3-y2
    det = dx1*dy2 - dx2*dy1
    if det >= 0:
        raise ValueError("Expected clockwise grid corners")
    dx, dy = x0-x1+x2-x3, y0-y1+y2-y3
    g, h = (dx*dy2 - dx2*dy)/det, (dx1*dy - dx*dy1)/det
    if min(1+g, 1+h, 1+g+h) <= 0:
        raise ValueError("Invalid camera perspective")

    def bit(x, y):
        u, v = (x + 0.5) / 64, (y + 0.5) / rows
        scale = 1 + g*u + h*v
        col = int((x0*(1-u-v) + x1*u*(1+g) + x3*v*(1+h))/scale)
        row = int((y0*(1-u-v) + y1*u*(1+g) + y3*v*(1+h))/scale)
        if col < 1 or col + 1 >= width or row < 1 or row + 1 >= height:
            raise ValueError("Grid too close to edge")
        total = sum(frame[(row + dy) * width + col + dx] for dy in (-1, 0, 1) for dx in (-1, 0, 1))
        return int(total >= threshold * 9)

    if not all(bit(x, y) for x in range(64) for y in (0, rows - 1)):
        raise ValueError("Incomplete grid border")
    blocks = []
    for slot in range(slots):
        left, row = 32 * (slot % 2), 1 + slot // 2
        if not bit(left, row) or not bit(left + 31, row):
            raise ValueError(f"Missing alignment mark at slot {slot}")
        word = sum(bit(left + k + 1, row) << (29 - k) for k in range(30))
        if not word:
            continue
        stored, check = word >> 8, word & 255
        if (slot != len(blocks) or not 1 <= stored <= 3776000 or
                (stored + 17 * slot) % 251 != check or stored - 1 in blocks):
            raise ValueError(f"Unreadable page number at slot {slot}")
        blocks.append(stored - 1)
    if len(blocks) < (61 if slots == 120 else 7) or blocks[:6] != list(first_six):
        raise ValueError("Grid does not match the six numbers on the panel")
    return blocks


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("width", type=int)
    parser.add_argument("height", type=int)
    parser.add_argument("--corners", type=float, nargs=8, required=True)
    parser.add_argument("--visible", type=int, nargs=6, required=True)
    parser.add_argument("--threshold", type=int, default=155)
    parser.add_argument("--slots", type=int, choices=(60, 120), default=60)
    args = parser.parse_args()
    if not 0 < args.width <= 8192 or not 0 < args.height <= 8192:
        parser.error("Expected dimensions between 1 and 8192")
    try:
        pixels = sys.stdin.buffer.read(args.width * args.height + 1)
        blocks = read_grid(pixels, args.width, args.height, args.corners, args.visible, args.threshold,
                           slots=args.slots)
    except ValueError as exc:
        parser.error(str(exc))
    print(*blocks, sep="\n")
    if len(blocks) == args.slots:
        print("All slots occupied. More pages may have failed.", file=sys.stderr)


if __name__ == "__main__":
    main()
