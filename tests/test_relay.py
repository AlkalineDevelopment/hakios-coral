"""Host-only checks for the two RAM relay layouts."""
import gzip
import hashlib
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from relay_root import archive
from resident import ADDRESS, MAXIMUM, STAGE, describe


def read_cpio(blob):
    data = gzip.decompress(blob)
    files = {}
    i = 0
    while data[i:i+6] == b"070701":
        fields = [int(data[j:j+8], 16) for j in range(i+6, i+110, 8)]
        n = fields[11]
        name = data[i+110:i+110+n-1].decode("ascii")
        start = (i+110+n+3) & ~3
        end = start+fields[6]
        if name == "TRAILER!!!":
            if any(data[end:]) or len(data) % 512:
                raise ValueError("bad trailer")
            return files
        if name in files or fields[2:4] != [0, 0] or data[i+110+n-1]:
            raise ValueError("bad entry")
        files[name] = (fields[1], data[start:end])
        i = (end+3) & ~3
    raise ValueError("missing trailer")


class Relay(unittest.TestCase):
    def test_touch_bus_selection(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "touch"
            subprocess.run(["clang", "-std=c11", "-O1", "-Wall", "-Wextra", "-Werror",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            Path(__file__).with_name("relay_touch.c"), "-o", exe], check=True)
            subprocess.run([exe], check=True)

    def setUp(self):
        self.init = b"\x7fELF\x02\x01" + bytes(12) + b"\xb7\x00" + bytes(96)
        image = bytearray(8192)
        struct.pack_into("<QQQ", image, 8, 0x80000, len(image), 10)
        image[56:60] = b"ARM\x64"
        image[128:143] = b"test image data"
        self.image = bytes(image)

    def test_bundled(self):
        output = archive(self.init, self.image)
        self.assertEqual(output, archive(self.init, self.image))
        files = read_cpio(output)
        self.assertEqual(files["init"], (0o100700, self.init))
        self.assertEqual(files["Image"], (0o100400, self.image))
        self.assertNotIn("ram.usb", files)
        self.assertNotIn("bin/sh", files)

    def test_usb_manifest(self):
        files = read_cpio(archive(self.init, self.image, usb_image=True))
        self.assertNotIn("Image", files)
        mode, blob = files["ram.usb"]
        self.assertEqual(mode, 0o100400)
        self.assertEqual(struct.unpack("<8sQQ32s", blob),
                         (b"CORALUSB", len(self.image), 0, hashlib.sha256(self.image).digest()))

    def test_invalid_input(self):
        with self.assertRaises(ValueError):
            archive(self.init[:6], self.image)
        for bad in (b"", self.image[1:], self.image + b"x",
                    self.image.replace(b"ARM\x64", b"xxxx")):
            with self.assertRaises(ValueError):
                archive(self.init, bad, usb_image=True)

    def test_disk_identity_and_bounds(self):
        with tempfile.TemporaryDirectory() as temp:
            disk = Path(temp) / "disk"
            with disk.open("wb") as stream:
                stream.truncate(STAGE + 16384)
                stream.seek(32)
                stream.write(struct.pack("<4sIQ", b"NXSB", 4096, 1024))
                stream.seek(STAGE)
                stream.write(struct.pack("<16sIQQQQ", b"HAKIOSSPARSE1", 4096, 2, 1, 4096, 4104))
                stream.seek(STAGE + 4096)
                stream.write(struct.pack("<I", 1))
            image = bytearray(self.image)
            meta = describe(disk)
            image[256:256+len(meta)] = meta
            files = read_cpio(archive(self.init, image, disk=disk))
            self.assertEqual(files["Image"][1], image)
            manifest = struct.unpack("<8sQQ32s", files["ram.usb"][1])
            self.assertEqual(manifest, (b"CORALUSB", disk.stat().st_size, ADDRESS,
                                        hashlib.sha256(disk.read_bytes()).digest()))
            with disk.open("r+b") as stream:
                stream.seek(STAGE + 4104)
                stream.write(b"x")
            with self.assertRaises(ValueError):
                archive(self.init, image, disk=disk)
            for size in (STAGE, STAGE + 16385, STAGE + 32768, MAXIMUM + 16384):
                with disk.open("r+b") as stream:
                    stream.truncate(size)
                with self.assertRaises(ValueError):
                    describe(disk)


if __name__ == "__main__":
    unittest.main()
