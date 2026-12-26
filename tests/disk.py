"""Generate synthetic GPT metadata for validation. No real partition contents."""

import struct
import zlib

# Independently expressed in bytes as reported by the bootloader.
SIZES = {
    "ssd": 0x2000,
    "persist": 0x2000000,
    "misc": 0x100000,
    "keystore": 0x80000,
    "frp": 0x80000,
    "boot_a": 0x4000000,
    "boot_b": 0x4000000,
    "modem_a": 0x6000000,
    "modem_b": 0x6000000,
    "klog": 0x800000,
    "metadata": 0x1000000,
    "vbmeta_system_a": 0x10000,
    "vbmeta_system_b": 0x10000,
    "super": 0x245800000,
    "userdata": 0x1B657FB000,
}
BLOCK = 4096
LAST = (128 << 18) - 1


def header_crc(h):
    struct.pack_into("<I", h, 16, 0)
    struct.pack_into("<I", h, 16, zlib.crc32(h[:92]))


def table_crc(h, t):
    (count,) = struct.unpack_from("<I", h, 80)
    struct.pack_into("<I", h, 88, zlib.crc32(t[: count * 128]))
    header_crc(h)


def build(scenario="ok"):
    h = bytearray(BLOCK)
    t = bytearray(4 * BLOCK)
    struct.pack_into(
        "<8sIIIIQQQQ16sQII",
        h,
        0,
        b"EFI PART",
        0x10000,
        92,
        0,
        0,
        1,
        LAST,
        6,
        LAST - 5,
        b"coral-lab-disk",
        2,
        128,
        128,
    )
    lba = 256
    for i, (name, size) in enumerate(SIZES.items()):
        blocks = size // BLOCK
        if scenario == "different" and name == "userdata":
            blocks -= 1
        struct.pack_into(
            "<16s16sQQQ72s",
            t,
            128 * i,
            b"synthetic",
            (i + 1).to_bytes(16, "little"),
            lba,
            lba + blocks - 1,
            0,
            name.encode("utf-16-le"),
        )
        lba += blocks
    assert lba < LAST - 5
    if scenario == "short":
        struct.pack_into("<I", h, 80, 32)
    table_crc(h, t)
    if scenario == "header":
        h[16] ^= 1
    if scenario == "entries":
        t[56] ^= 1
    if scenario == "wrong_lba":
        struct.pack_into("<Q", h, 72, 50)
        header_crc(h)
    return h, t


def fixture(path, scenario):
    h, t = build(scenario)
    # A sparse file. No bytes are present beyond the first 24 KiB.
    with path.open("xb") as f:
        f.truncate((LAST + 1) * BLOCK)
        f.seek(BLOCK)
        f.write(h)
        f.write(t)
