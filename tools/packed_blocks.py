# SPDX-License-Identifier: MIT
"""Read-only APFS block records for the Coral RAM disk. Use one independent LZ4 block per page."""
import ctypes
import ctypes.util
import struct

BLOCK = 4096
MAGIC = b"CORALSPARSE2".ljust(16, b"\0")
HEADER = struct.Struct("<16sIQQQQQ")
LENGTH = struct.Struct("<H")
INDEX = struct.Struct("<I")


class Codec:
    """The Linux and Homebrew liblz4 use the same raw block format as XNU."""

    def __init__(self, *, high_compression=False):
        name = ctypes.util.find_library("lz4")
        if not name:
            raise ValueError("Install the lz4 library to pack a startup disk")
        lib = ctypes.CDLL(name)
        self.compress = lib.LZ4_compress_HC if high_compression else lib.LZ4_compress_default
        self.level = (7,) if high_compression else ()
        self.decode = lib.LZ4_decompress_safe
        for fn in (self.compress, self.decode):
            fn.restype = ctypes.c_int
            fn.argtypes = (ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int, ctypes.c_int)
        if high_compression:
            self.compress.argtypes += (ctypes.c_int,)
        self.scratch = ctypes.create_string_buffer(BLOCK)

    def encode(self, raw):
        if len(raw) != BLOCK:
            raise ValueError("Wrong source block length")
        n = self.compress(raw, self.scratch, BLOCK, BLOCK - 1, *self.level)
        return self.scratch.raw[:n] if n else raw

    def read(self, payload):
        if not 0 < len(payload) <= BLOCK:
            raise ValueError("Invalid record length")
        if len(payload) == BLOCK:
            return payload
        if self.decode(payload, self.scratch, len(payload), BLOCK) != BLOCK:
            raise ValueError("Invalid LZ4 block")
        return self.scratch.raw


def source_page(source, number):
    source.seek(number * BLOCK)
    raw = source.read(BLOCK)
    if len(raw) != BLOCK:
        raise ValueError("Short read from APFS source")
    return raw


def write_records(image, source, total, ordered, budget, *, high_compression=False):
    """Use one-based byte offsets so offset zero always means a missing page."""
    codec = Codec(high_compression=high_compression)
    start = image.tell()
    table = bytearray(BLOCK + total * INDEX.size)
    image.seek(start + len(table))
    size = 0
    previous = -1
    for number in ordered:
        if not previous < number < total:
            raise ValueError("Invalid block order or index")
        previous = number
        raw = source_page(source, number)
        data = codec.encode(raw)
        length = LENGTH.size + len(data)
        if size + length > budget or size + length > 0xffffffff:
            raise ValueError("Packed image exceeds resident budget")
        INDEX.pack_into(table, BLOCK + INDEX.size * number, size + 1)
        image.write(LENGTH.pack(len(data)))
        image.write(data)
        size += length
    if not size:
        raise ValueError("Empty image")
    HEADER.pack_into(table, 0, MAGIC, BLOCK, total, len(ordered), BLOCK, len(table), size)
    image.seek(start)
    image.write(table)
    image.seek(size, 1)
    return table, size


def check_records(image, source, table, ordered, size):
    """Check the stored index, complete decoding and equality to the original disk."""
    codec = Codec()
    if image.read(len(table)) != table:
        raise ValueError("Incorrect packed index")
    base = image.tell()
    for number in ordered:
        pos, = INDEX.unpack_from(table, BLOCK + number * INDEX.size)
        if pos != image.tell() - base + 1:
            raise ValueError("Non-contiguous block record")
        prefix = image.read(LENGTH.size)
        if len(prefix) != LENGTH.size:
            raise ValueError("Short record header")
        n, = LENGTH.unpack(prefix)
        if not 0 < n <= BLOCK or image.tell() - base + n > size:
            raise ValueError("Block record out of bounds")
        payload = image.read(n)
        if len(payload) != n or codec.read(payload) != source_page(source, number):
            raise ValueError(f"Packed block {number} differs from input")
    if image.tell() != base + size:
        raise ValueError("Unexpected packed data size")
