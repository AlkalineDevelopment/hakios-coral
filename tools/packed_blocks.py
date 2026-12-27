# SPDX-License-Identifier: MIT
"""Read-only APFS records. V3 through V5 can share a record across 16 consecutive pages."""
import ctypes
import ctypes.util
import struct
import sys
import zlib
from array import array

BLOCK = 4096
MAGIC = b"CORALSPARSE2".ljust(16, b"\0")
GROUP_MAGIC = b"CORALSPARSE3".ljust(16, b"\0")
DEFLATE_MAGIC = b"CORALSPARSE4".ljust(16, b"\0")
ZSTD_MAGIC = b"CORALSPARSE5".ljust(16, b"\0")
GROUP = 16
SHARED = 1 << 31
HEADER = struct.Struct("<16sIQQQQQ")
LENGTH = struct.Struct("<H")
INDEX = struct.Struct("<I")


class Codec:
    """The Linux and Homebrew liblz4 use the same raw block format as XNU."""

    def __init__(self, *, high_compression=False, pages=1):
        if pages not in (1, GROUP):
            raise ValueError("Unsupported LZ4 unit")
        self.unit = BLOCK * pages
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
        self.scratch = ctypes.create_string_buffer(self.unit)

    def encode(self, raw):
        if len(raw) != self.unit:
            raise ValueError("Wrong source block length")
        n = self.compress(raw, self.scratch, self.unit, self.unit - 1, *self.level)
        return self.scratch.raw[:n] if n else raw

    def read(self, payload):
        if not 0 < len(payload) <= self.unit:
            raise ValueError("Invalid record length")
        if len(payload) == self.unit:
            return payload
        if self.decode(payload, self.scratch, len(payload), self.unit) != self.unit:
            raise ValueError("Invalid LZ4 block")
        return self.scratch.raw


class ZstdCodec:
    """One checksummed frame per 64 KiB group. No dictionaries or external history."""

    unit = BLOCK * GROUP

    def __init__(self):
        name = ctypes.util.find_library("zstd")
        if not name:
            raise ValueError("Install libzstd to pack or verify V5 startup disks")
        self.lib = lib = ctypes.CDLL(name)
        ptr, size, num = ctypes.c_void_p, ctypes.c_size_t, ctypes.c_int

        def bind(fn, result, *args):
            fn.restype = result
            fn.argtypes = args

        bind(lib.ZSTD_createCCtx, ptr)
        bind(lib.ZSTD_freeCCtx, size, ptr)
        bind(lib.ZSTD_CCtx_setParameter, size, ptr, num, num)
        bind(lib.ZSTD_compressBound, size, size)
        bind(lib.ZSTD_compress2, size, ptr, ptr, size, ptr, size)
        bind(lib.ZSTD_decompress, size, ptr, size, ptr, size)
        bind(lib.ZSTD_getFrameContentSize, ctypes.c_ulonglong, ptr, size)
        bind(lib.ZSTD_findFrameCompressedSize, size, ptr, size)
        self.scratch = ctypes.create_string_buffer(lib.ZSTD_compressBound(self.unit))
        self.ctx = None

    def __del__(self):
        if getattr(self, "ctx", None):
            self.lib.ZSTD_freeCCtx(self.ctx)

    def encode(self, raw):
        if len(raw) != self.unit:
            raise ValueError("Wrong Zstd source length")
        if not self.ctx:
            self.ctx = self.lib.ZSTD_createCCtx()
            # ZSTD_c_compressionLevel and ZSTD_c_checksumFlag in zstd.h.
            if (not self.ctx or self.lib.ZSTD_CCtx_setParameter(self.ctx, 100, 19) != 19 or
                    self.lib.ZSTD_CCtx_setParameter(self.ctx, 201, 1) != 1):
                raise ValueError("Cannot configure Zstd compression")
        n = self.lib.ZSTD_compress2(self.ctx, self.scratch, len(self.scratch), raw, self.unit)
        if not 0 < n <= len(self.scratch):
            raise ValueError("Zstd compression failed")
        return self.scratch[:n] if n < self.unit else raw

    def read(self, data):
        # Single segment implies window == content size. Require the checksum
        # bit and reject reserved flags and any dictionary field.
        n = len(data)
        if (not 5 <= n < self.unit or data[:4] != b"\x28\xb5\x2f\xfd" or data[4] & 0x3f != 0x24 or
                self.lib.ZSTD_getFrameContentSize(data, n) != self.unit or
                self.lib.ZSTD_findFrameCompressedSize(data, n) != n or
                self.lib.ZSTD_decompress(self.scratch, self.unit, data, n) != self.unit):
            raise ValueError("Invalid Zstd group")
        return self.scratch[:self.unit]


def inflate_group(data):
    """Accept one complete zlib stream, matching the kernel's exact length checks."""
    stream = zlib.decompressobj()
    try:
        raw = stream.decompress(data, BLOCK * GROUP + 1)
    except zlib.error as error:
        raise ValueError("Invalid compressed group") from error
    if len(raw) != BLOCK * GROUP or not stream.eof or stream.unused_data or stream.unconsumed_tail:
        raise ValueError("Invalid group extent")
    return raw


def source_page(source, number, pages=1):
    source.seek(number * BLOCK)
    raw = source.read(BLOCK * pages)
    if len(raw) != BLOCK * pages:
        raise ValueError("Short read from APFS source")
    return raw


class PackedBase:
    """Read a previous disk in block order. The output still needs full source verification."""

    def __init__(self, stream, start, total):
        self.stream = stream
        stream.seek(start)
        header = stream.read(HEADER.size)
        if len(header) != HEADER.size:
            raise ValueError("Truncated reference disk")
        magic, unit, count, used, index, records, size = HEADER.unpack(header)
        self.deflate = magic == DEFLATE_MAGIC
        self.zstd = magic == ZSTD_MAGIC
        self.grouped = magic == GROUP_MAGIC or self.deflate or self.zstd
        if (magic not in (MAGIC, GROUP_MAGIC, DEFLATE_MAGIC, ZSTD_MAGIC) or
                (unit, count, index, records) != (BLOCK, total, BLOCK, BLOCK + INDEX.size * total)):
            raise ValueError("Reference must be a packed disk of the same geometry")
        minimum = used if self.zstd else 3 * used
        if not 0 < used <= total or not minimum <= size <= (BLOCK + LENGTH.size) * used or size >= SHARED:
            raise ValueError("Invalid reference payload extent")
        self.start = start + records
        self.end = self.start + size
        if stream.seek(0, 2) != (self.end + 16383) & ~16383:
            raise ValueError("Reference size differs from the header")
        stream.seek(start + index)
        self.slots = array("I")
        self.slots.frombytes(stream.read(total * INDEX.size))
        if sys.byteorder == "big":
            self.slots.byteswap()
        if len(self.slots) != total or total - self.slots.count(0) != used:
            raise ValueError("Invalid reference page count")
        for i, entry in enumerate(self.slots):
            if not entry:
                continue
            if not 0 < (entry & (SHARED - 1)) <= size - LENGTH.size:
                raise ValueError("Invalid packed page offset")
            if entry & SHARED:
                first = i - i % GROUP
                if (not self.grouped or first + GROUP > total or self.slots[first] != entry or
                        (first == i and self.slots[first:first + GROUP].count(entry) != GROUP)):
                    raise ValueError("Incomplete packed group")

    def read(self, number, pages=1):
        """Read the next retained record without following offsets into arbitrary data."""
        flag = SHARED if pages == GROUP else 0
        if self.slots[number] != ((self.stream.tell() - self.start + 1) | flag):
            raise ValueError("Non-contiguous reference record")
        prefix = self.stream.read(LENGTH.size)
        if len(prefix) != LENGTH.size:
            raise ValueError("Short reference record")
        n, = LENGTH.unpack(prefix)
        if not 0 < n <= BLOCK * pages or self.stream.tell() + n > self.end:
            raise ValueError("Reference record out of bounds")
        data = self.stream.read(n)
        if len(data) != n:
            raise ValueError("Short reference payload")
        return data


def smaller_groups(source, base, starts):
    """Add real source pages when a complete group costs less than the retained pages."""
    if base is None or not (base.deflate or base.zstd):
        raise ValueError("Filling groups requires a V4 or V5 base")
    codec = ZstdCodec() if base.zstd else None
    extra = set()
    before = base.stream.tell()
    try:
        for first in range(0, len(base.slots) - GROUP + 1, GROUP):
            entries = base.slots[first:first + GROUP]
            # Keep complete records and empty groups untouched. Do not
            # bridge container boundaries or add an unobserved header.
            if (entries.count(0) in (0, GROUP) or
                    any(first <= start < first + GROUP for start in starts)):
                continue
            # The writer validates and consumes these same records in order.
            offset = next(value for value in entries if value)
            base.stream.seek(base.start + offset - 1)
            occupied = sum(LENGTH.size + len(base.read(first + i))
                           for i, value in enumerate(entries) if value)
            raw = source_page(source, first, GROUP)
            data = codec.encode(raw) if codec else zlib.compress(raw, 5)
            if len(data) < GROUP * BLOCK and LENGTH.size + len(data) < occupied:
                extra.update(first + i for i, value in enumerate(entries) if not value)
    finally:
        base.stream.seek(before)
    return extra


def write_records(image, source, total, ordered, budget, *, high_compression=False, base=None,
                  grouped=False, deflate=False, zstd=False):
    """Use one-based byte offsets so offset zero always means a missing page."""
    codec = Codec(high_compression=high_compression)
    zstd = zstd or (base is not None and base.zstd)
    if deflate and zstd:
        raise ValueError("Choose one group compression format")
    deflate = deflate or (base is not None and base.deflate and not zstd)
    grouped = grouped or deflate or zstd or (base is not None and base.grouped)
    wide = Codec(high_compression=high_compression, pages=GROUP) if grouped else None
    encoder = ZstdCodec() if zstd else wide
    start = image.tell()
    table = bytearray(BLOCK + total * INDEX.size)
    image.seek(start + len(table))
    size = 0
    def emit(number, pages, data):
        nonlocal size
        length = LENGTH.size + len(data)
        if size + length > budget or size + length >= SHARED:
            raise ValueError("Packed image exceeds resident budget")
        entry = (size + 1) | (SHARED if pages == GROUP else 0)
        for k in range(number, number + pages):
            INDEX.pack_into(table, BLOCK + INDEX.size * k, entry)
        image.write(LENGTH.pack(len(data)))
        image.write(data)
        size += length

    if any(not 0 <= b < total or (i and ordered[i - 1] >= b) for i, b in enumerate(ordered)):
        raise ValueError("Invalid block order or index")
    at = 0
    while at < len(ordered):
        number = ordered[at]
        full = (grouped and number % GROUP == 0 and at + GROUP <= len(ordered)
                and ordered[at + GROUP - 1] == number + GROUP - 1)
        pages = GROUP if full else 1
        at += pages
        was_shared = full and base is not None and base.slots[number] & SHARED
        if was_shared:
            previous = base.read(number, GROUP)
            if (base.deflate, base.zstd) == (deflate, zstd):
                emit(number, GROUP, previous)
                continue
        # Preserve holes. Even a single absent page precludes a shared record.
        if full:
            raw = source_page(source, number, GROUP)
            if was_shared:
                decode = inflate_group if base.deflate else wide.read
                if decode(previous) != raw:
                    raise ValueError(f"Reference group {number} differs from input")
            data = zlib.compress(raw, 5) if deflate else encoder.encode(raw)
            if len(data) < GROUP * BLOCK:
                if base is not None and not was_shared:
                    for k in range(number, number + GROUP):
                        if base.slots[k]:
                            start_byte = (k - number) * BLOCK
                            if codec.read(base.read(k)) != raw[start_byte:start_byte + BLOCK]:
                                raise ValueError(f"Reference block {k} differs from input")
                emit(number, GROUP, data)
                continue
        for k in range(number, number + pages):
            if base is not None and not was_shared and base.slots[k]:
                data = base.read(k)
            else:
                data = codec.encode(source_page(source, k))
            emit(k, 1, data)
    if not size:
        raise ValueError("Empty image")
    if base is not None and base.stream.tell() != base.end:
        raise ValueError("Unconsumed reference records")
    magic = ZSTD_MAGIC if zstd else DEFLATE_MAGIC if deflate else GROUP_MAGIC if grouped else MAGIC
    HEADER.pack_into(table, 0, magic, BLOCK, total, len(ordered), BLOCK, len(table), size)
    image.seek(start)
    image.write(table)
    image.seek(size, 1)
    return table, size


def check_records(image, source, table, ordered, size):
    """Check the stored index, complete decoding and equality to the original disk."""
    codec = Codec()
    deflate = table[:16] == DEFLATE_MAGIC
    zstd = table[:16] == ZSTD_MAGIC
    grouped = table[:16] == GROUP_MAGIC or deflate or zstd
    wide = ZstdCodec() if zstd else Codec(pages=GROUP) if grouped else None
    if image.read(len(table)) != table:
        raise ValueError("Incorrect packed index")
    base = image.tell()
    at = 0
    while at < len(ordered):
        number = ordered[at]
        pos, = INDEX.unpack_from(table, BLOCK + number * INDEX.size)
        pages = GROUP if pos & SHARED else 1
        if pages == GROUP:
            if (not grouped or number % GROUP or at + GROUP > len(ordered) or
                    any(ordered[at + k] != number + k or
                        INDEX.unpack_from(table, BLOCK + (number + k) * INDEX.size)[0] != pos
                        for k in range(GROUP))):
                raise ValueError("Inconsistent shared record")
            pos &= SHARED - 1
        at += pages
        if pos != image.tell() - base + 1:
            raise ValueError("Non-contiguous block record")
        prefix = image.read(LENGTH.size)
        if len(prefix) != LENGTH.size:
            raise ValueError("Short record header")
        n, = LENGTH.unpack(prefix)
        if not 0 < n <= BLOCK * pages or image.tell() - base + n > size:
            raise ValueError("Block record out of bounds")
        payload = image.read(n)
        decode = (inflate_group if deflate else wide.read) if pages == GROUP else codec.read
        if len(payload) != n or decode(payload) != source_page(source, number, pages):
            raise ValueError(f"Packed block {number} differs from input")
    if image.tell() != base + size:
        raise ValueError("Unexpected packed data size")
