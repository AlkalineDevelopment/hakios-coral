"""Check the target-name selection and minimum evidence for timed RAM startup."""
import os
import re
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from target_profile import lab_unit, profile, stage_epoch


SCREEN = (828, 1792, 2)
ARTWORK = {b"artwork-scale-factor": struct.pack("<I", 2), b"artwork-device-subtype": struct.pack("<I", 1792),
           b"artwork-display-gamut": b"P3\0", b"artwork-device-idiom": b"phone\0"}


def target_blob(target=b"N104\x00", screen=SCREEN, artwork=ARTWORK, model_id=bytes(range(20))):
    root = [(b"target-type", target), (b"model", b"iPhone12,1\0"),
            (b"compatible", b"N104AP\0iPhone12,1\0AppleARM\0"),
            (b"serial-number", b"test-only\0")]
    product = [(b"unique-model", b"N104AP\0"), (b"sub-product-type", b"iPhone12,1\0"),
               (b"product-name", b"test-product\0"), (b"product-id", model_id), *artwork.items()]
    data = b"t8030".ljust(32, b"\0") + struct.pack("<3I", *screen) + struct.pack("<4I", len(root), len(product), 0, 0)
    for key, value in root + product:
        data += struct.pack("<32sI", key, len(value)) + value + bytes(-len(value) % 4)
    return struct.pack("<4sII", b"IDNT", 1, 12 + len(data)) + data


class Startup(unittest.TestCase):
    def test_screen_evidence(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "startup"
            subprocess.run(["clang", "-std=c11", "-O1", "-Wall", "-Wextra", "-Werror",
                            "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                            Path(__file__).with_name("startup.c"), "-o", exe], check=True)
            subprocess.run([exe], check=True)

    def test_only_selected_properties(self):
        header = profile(target_blob())
        self.assertEqual(header.count("static const uint8_t"), 6)
        for name in ("target_type", "model", "compatible", "unique_model", "sub_product_type"):
            self.assertIn(f"os_{name}[]", header)
        self.assertIn("os_product_id[] = {" + ",".join(map(str, range(20))) + "};", header)
        for wrong in (b"", bytes(19), bytes(21)):
            with self.assertRaises(ValueError):
                profile(target_blob(model_id=wrong))
        self.assertNotIn("serial", header)
        self.assertNotIn(",".join(map(str, b"test-only")), header)
        self.assertNotIn(",".join(map(str, b"test-product")), header)

    def test_iphone_screen(self):
        header = profile(target_blob())
        self.assertIn("#define OS_SCREEN {828,1792}\n#define OS_SCREEN_SCALE 2\n", header)
        rows = dict(re.findall(r'X\("(artwork-[a-z-]+)", ([0-9,]+)\)', header))
        self.assertEqual({k: bytes(map(int, v.split(","))) for k, v in rows.items()},
                         {**{k.decode(): v for k, v in ARTWORK.items()}, "artwork-display-gamut": b"sRGB\0"})
        factor, subtype = b"artwork-scale-factor", b"artwork-device-subtype"
        for options in (dict(screen=(1440, 3040, 3)), dict(screen=(828, 1792, 3)),
                        dict(artwork={}), dict(artwork={factor: ARTWORK[factor]}),
                        dict(artwork={**ARTWORK, factor: struct.pack("<I", 3)}),
                        dict(artwork={**ARTWORK, subtype: struct.pack("<I", 2436)}),
                        dict(artwork={**ARTWORK, b"artwork-other": bytes(65)}),
                        dict(artwork={**ARTWORK, b'artwork-"x': b"1\0"})):
            with self.subTest(options=options), self.assertRaises(ValueError):
                profile(target_blob(**options))

    def test_stable_private_platform_input(self):
        with tempfile.TemporaryDirectory() as td:
            path = Path(td) / "unit"
            with self.assertRaises(FileNotFoundError):
                lab_unit(path)
            created = lab_unit(path, create=True)
            self.assertRegex(created, r"^#define CORAL_LAB_UNIT 0x[0-9a-f]{16}ULL\n")
            self.assertRegex(created, r'\n#define CORAL_LAB_LABEL "LAB[0-9A-F]{9}"\n')
            fields = re.findall(r"#define CORAL_LAB_(?:WIFI|BT) \{([0-9,]+)\}", created)
            self.assertEqual(len(fields), 2)
            wifi, bt = (bytes(map(int, s.split(","))) for s in fields)
            self.assertNotEqual(wifi, bt)
            for mac in (wifi, bt):
                self.assertEqual(len(mac), 6)
                self.assertEqual(mac[0] & 3, 2)
            self.assertEqual(lab_unit(path), created)
            self.assertEqual(lab_unit(path, create=True), created)
            path.write_bytes(bytes(range(8)))
            self.assertIn("0x0706050403020100ULL", lab_unit(path))
            self.assertNotEqual(created.splitlines()[1:], lab_unit(path).splitlines()[1:])
            link = Path(td) / "link"
            link.symlink_to(path)
            with self.assertRaises(OSError):
                lab_unit(link, create=True)
            path.chmod(0o644)
            with self.assertRaises(ValueError):
                lab_unit(path)
            path.chmod(0o600)
            for bad in (b"", bytes(7), bytes(8), b"\xff"*8, bytes(9)):
                path.write_bytes(bad)
                with self.assertRaises(ValueError):
                    lab_unit(path, create=True)
                self.assertEqual(path.read_bytes(), bad)

    def test_direct_stage_calendar(self):
        with tempfile.TemporaryDirectory() as td:
            src = Path(td) / "stage"
            src.touch()
            with self.assertRaises(ValueError):
                stage_epoch(src)
            with src.open("wb") as f:
                f.truncate(4 << 20)
            os.utime(src, (1700000000, 1700000000))
            self.assertEqual(stage_epoch(src), "#define CORAL_STAGE_EPOCH 1700000000ULL\n")
            # The Metal profile has one larger size and nothing in between.
            for size, good in ((8 << 20, False), (16 << 20, True), ((16 << 20) + 4096, False), (4 << 20, True)):
                with src.open("wb") as f:
                    f.truncate(size)
                os.utime(src, (1700000000, 1700000000))
                if good:
                    self.assertIn("1700000000ULL", stage_epoch(src))
                else:
                    with self.assertRaises(ValueError):
                        stage_epoch(src)
            # The first direct build can replace an existing profile before
            # a lab unit has been provisioned. Verification only reads it.
            identity, header, unit = (Path(td) / name for name in ("identity", "header", "unit"))
            identity.write_bytes(target_blob())
            header.write_text("previous profile")
            script = Path(__file__).resolve().parents[1] / "tools/target_profile.py"
            args = [sys.executable, "-B", script, identity, header, "--stage", src, "--unit", unit]
            subprocess.run([*args, "--create-unit"], check=True)
            generated = header.read_text()
            self.assertIn(lab_unit(unit), generated)
            subprocess.run(args, check=True)
            self.assertEqual(header.read_text(), generated)
            data = unit.read_bytes()
            args[4] = unit
            clash = subprocess.run(args, capture_output=True)
            self.assertIn(b"output aliases input", clash.stderr)
            self.assertEqual(data, unit.read_bytes())
            link = src.with_name("link")
            link.symlink_to(src)
            with self.assertRaises(ValueError):
                stage_epoch(link)
            for invalid in (0, 4000000000):
                os.utime(src, (invalid, invalid))
                with self.assertRaises(ValueError):
                    stage_epoch(src)

    def test_reject_wrong_restore_or_truncated_fields(self):
        raw = target_blob()
        for malformed in (raw[:71], raw[:-1], raw + b"x", target_blob(b"VOID\0"),
                          raw.replace(b"iPhone12,1", b"iPhone00,0"), raw.replace(b"N104AP", b"BADBAD")):
            with self.assertRaises(ValueError):
                profile(malformed)

if __name__ == "__main__":
    unittest.main()
