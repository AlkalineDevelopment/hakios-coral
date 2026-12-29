"""Host checks of the Metal plug-in's delivery. No firmware, no Apple shaders."""
import os
from pathlib import Path
import stat
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import metal_bundle
import metal_sweep
import pixel_startup

KEY = "0123456789abcdef01234567-a640"
SOURCE = f"""
const char *coral_key(void) {{ static const char key[]="\\0" "{KEY}"; return key+1; }}
int coral_value(int x) {{ return x*3; }}
"""


def seed(body=b"words"):
    data = b"HMC2" + body
    value = 0xcbf29ce484222325
    for byte in data:
        value = ((value ^ byte) * 0x100000001b3) & (1 << 64) - 1
    return data + struct.pack("<Q", value)


def compiled(folder, source, *flags, sign=True):
    out = folder / "HakiosMetal"
    (folder / "plugin.c").write_text(source)
    subprocess.run(["xcrun", "--sdk", "iphoneos", "clang", "-O2", "-bundle", *flags, folder / "plugin.c",
                    "-o", out], check=True)
    if sign:
        subprocess.run(["codesign", "--force", "--sign", "-", "--timestamp=none", "--identifier",
                        "com.hakios.metal", out], check=True, stderr=subprocess.DEVNULL)
    return out.read_bytes()


class Decisions(unittest.TestCase):
    def test_native(self):
        with tempfile.TemporaryDirectory() as folder:
            for name, *more in (("metal_stage",), ("metal_stage", "-DCORAL_METAL_FALLBACK"), ("metal_client",)):
                exe = Path(folder) / name
                subprocess.run(["clang", "-std=gnu11", "-O1", "-Wall", "-Wextra", "-Werror",
                                "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                                *more, ROOT / f"tests/{name}.c", "-o", exe], check=True)
                subprocess.run([exe], check=True)


class Sweep(unittest.TestCase):
    def test_carve(self):
        def library(size):
            return (b"MTLB" + bytes(12) + struct.pack("<Q", size)).ljust(size, b"x")
        archive = b"\xcf\xfa\xed\xfe" + bytes(96) + library(0x60) + b"MTLB" + b"\xff" * 0x60 + library(0x100)
        found = metal_sweep.carve(archive)
        self.assertEqual([size for _, size in found], [0x60, 0x100])
        self.assertTrue(all(archive[at:at + 4] == b"MTLB" for at, _ in found))
        self.assertEqual(metal_sweep.carve(archive[:-1])[1:], [])
        with self.assertRaises(ValueError):
            metal_sweep.carve(library(0x60))

    def test_output(self):
        text = ("sweep: vertex   a::b                            ok\n"
                "sweep: fragment name with space                 REFUSED: the front end refused it: x: ok\n"
                "sweep: kernel   k                               ok\n"
                "sweep: in all: vertex 1 of 1, fragment 0 of 1, kernel 1 of 1 compiled\n")
        self.assertEqual(metal_sweep.parse(text), [
            ("vertex", "a::b", ""), ("fragment", "name with space", "the front end refused it: x: ok"),
            ("kernel", "k", "")])
        with self.assertRaises(ValueError):
            metal_sweep.parse(text.rsplit("\n", 2)[0])


@unittest.skipUnless(sys.platform == "darwin", "needs the iPhoneOS SDK")
class Bundle(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory()
        cls.folder = Path(cls.temp.name)
        cls.target = ("-target", "arm64e-apple-ios16.5")
        cls.plugin = compiled(cls.folder, SOURCE, *cls.target)
        cls.good = {
            "": (0o40755, None), "share": (0o40755, None), metal_bundle.SEED: (0o40755, None),
            "HakiosMetal": (0o100755, cls.plugin),
            "Info.plist": (0o100444, metal_bundle.plistlib.dumps(dict(
                CFBundleExecutable="HakiosMetal", CFBundlePackageType="BNDL", NSPrincipalClass="HakiosMetalDevice"))),
            metal_bundle.SEED + "/01234567-" + "a" * 32 + ".stage": (0o100444, seed()),
            metal_bundle.SEED + "/01234567-" + "b" * 32 + ".stage": (0o100444, seed(b"other")),
        }

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def refuse(self, message, **changes):
        files = dict(self.good)
        for name, value in changes.pop("files", {}).items():
            if value is None:
                del files[name]
            else:
                files[name] = value
        with self.assertRaisesRegex(ValueError, message):
            metal_bundle.check(files, **changes)

    def test_accept(self):
        self.assertEqual(metal_bundle.check(self.good), (KEY, 2))
        self.assertEqual(metal_bundle.check(self.good, KEY), (KEY, 2))
        self.refuse("compiler key", key=KEY.replace("0", "f"))

    def test_modes_and_names(self):
        self.refuse("loaded by every", files={"HakiosMetal": (0o100700, self.plugin)})
        self.refuse("pass through", files={"share": (0o40700, None)})
        self.refuse("pass through", files={"": (0o40750, None)})
        self.refuse("file mode", files={"Info.plist": (0o100600, self.good["Info.plist"][1])})
        self.refuse("Unexpected link", files={"extra": (stat.S_IFLNK | 0o755, b"/")})
        self.refuse("unexpected files", files={"_CodeSignature": (0o40755, None)})
        self.refuse("unexpected files", files={"Info.plist": None})
        self.refuse("bundle information", files={"Info.plist": (0o100444, metal_bundle.plistlib.dumps(dict(
            CFBundleExecutable="HakiosMetal", CFBundlePackageType="BNDL", NSPrincipalClass="ArcturusDevice")))})

    def test_shaders(self):
        name = metal_bundle.SEED + "/01234567-" + "a" * 32 + ".stage"
        damaged = bytearray(seed())
        damaged[6] ^= 1
        for data in (bytes(damaged), seed()[:-1], b"", b"HMCS" + seed()[4:]):
            self.refuse("compiled shader", files={name: (0o100444, data)})
        other = metal_bundle.SEED + "/fedcba98-" + "a" * 32 + ".stage"
        self.refuse("several compilers", files={other: (0o100444, seed())})

    def test_code(self):
        def plugin(data):
            return {"files": {"HakiosMetal": (0o100755, data)}}
        # Any changed page, no signature, another architecture, live pointer authentication
        for at in (0x100, len(self.plugin) // 4, len(self.plugin) // 2):
            data = bytearray(self.plugin)
            data[at] ^= 0x40
            self.refuse("", **plugin(bytes(data)))
        self.refuse("signed", **plugin(compiled(self.folder, SOURCE, *self.target, "-Wl,-no_adhoc_codesign",
                                                sign=False)))
        self.refuse("arm64e bundle", **plugin(compiled(self.folder, SOURCE, "-target", "arm64-apple-ios16.5")))
        self.refuse("arm64e bundle", **plugin(self.plugin[:12] + b"\x06" + self.plugin[13:]))
        call = SOURCE + "int other(int); int coral_call(int x) { return other(x)+1; }\n"
        self.refuse("Pointer authentication", **plugin(compiled(self.folder, call, *self.target,
                                                                "-Wl,-undefined,dynamic_lookup")))

    def test_every_rewritten_class(self):
        for word in (0xd65f0bff, 0xd65f0fff, 0xd71f0800, 0xd73f0c01, 0xd61f081f, 0xd63f0c3f, 0xdac10000,
                     0xdac147f0, 0x9ac03000, 0xf8200400, 0xf8bff400):
            self.assertTrue(metal_bundle.authenticated(word), hex(word))
        # RET, BR, BLR, PACIBSP and AUTIBSP hints, LDR, EOR
        for word in (0xd65f03c0, 0xd61f0200, 0xd63f0100, 0xd503237f, 0xd50323ff, 0xf9400000, 0xca1e07d0, 0xd503201f):
            self.assertFalse(metal_bundle.authenticated(word), hex(word))

    def test_audit(self):
        with tempfile.TemporaryDirectory() as temporary:
            bundle = Path(temporary) / metal_bundle.NAME
            metal_bundle.extract(self.good, bundle)
            self.assertEqual({k: (stat.S_IMODE(m), d) for k, (m, d) in metal_bundle.read_folder(bundle).items()},
                             {k: (stat.S_IMODE(m), d) for k, (m, d) in self.good.items()})
            lines = (b"CORAL METAL ON\n\0CORAL METAL REQUIRED\n\0"
                     b"/System/Library/Extensions/HakiosMetal.bundle\0"
                     b"/private/var/db/hakios-metal-cache/trial\0kern.hakios.coral_metal\0")
            body = lines + b"".join(d for _, d in self.good.values() if d is not None)
            stage = body.ljust(16 << 20, b"\0")
            kernel = b"kernel coral_metal\0"
            image = b"-v metal_procs=PosterBoard,Setup\0" + kernel + stage
            check = pixel_startup.check_metal
            check(stage, kernel, image, bundle, "PosterBoard,Setup")
            check(b"other", kernel, b"other", None)
            for arguments in ((stage, kernel, image, None), (b"", kernel, b" metal_procs=", None),
                              (b"", kernel, b"", None, "Setup")):
                with self.assertRaisesRegex(ValueError, "Unexpected Metal"):
                    check(*arguments)
            for wrong in ("PosterBoard", "", "PosterBoard,Setup,", "PosterBoard Setup"):
                with self.assertRaisesRegex(ValueError, "Metal programs"):
                    check(stage, kernel, image, bundle, wrong)
            for bad, seen in ((stage[:-4096], kernel), (stage, b"kernel"),
                              (stage.replace(b"METAL ON", b"METAL NO"), kernel)):
                with self.assertRaisesRegex(ValueError, "do not agree"):
                    check(bad, seen, image, bundle, "PosterBoard,Setup")
            with self.assertRaisesRegex(ValueError, "does not hold"):
                check(stage.replace(seed(b"other"), bytes(len(seed(b"other")))), kernel, image, bundle, "PosterBoard,Setup")
            os.chmod(bundle / "HakiosMetal", 0o700)
            with self.assertRaisesRegex(ValueError, "loaded by every"):
                check(stage, kernel, image, bundle, "PosterBoard,Setup")


if __name__ == "__main__":
    unittest.main()
