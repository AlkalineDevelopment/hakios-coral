#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Sound and cameras: the audio DSP's driver against a model of its hardware.

The drivers are HakiOS's with this repository's patches, so these tests need the
pinned checkout, in $HAKIOS or $CORAL_LAB/hakios-dev. No Google file is used."""
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import adsp_firmware  # noqa: E402
import camera_sensors  # noqa: E402
import camera_tuning  # noqa: E402

LAB = Path(os.environ.get("CORAL_LAB", Path.home() / "Developer/coral-lab"))
COMMON = Path(os.environ.get("HAKIOS", LAB / "hakios-dev"))
SHA = re.search(r"^COMMON_SHA=(\w+)", (ROOT / "lab/sources.env").read_text(), re.M)[1]
CLANG = ["clang", "-std=gnu11", "-O1", "-g", "-Wall", "-Wextra", "-Wno-unused-parameter", "-Wno-deprecated-declarations", "-Wno-gnu-include-next",
         "-fsanitize=address,undefined", "-fno-sanitize-recover=all"]


def firmware(folder):
    """A made-up image of the real one's shape: the table, its hashes and four parts, one longer than its file."""
    base = adsp_firmware.MEMORY
    rows = [(0, 0, 0, 0, 7 << 24, 0), (0, base + 0x01E00000, 0x140, 0x2000, 2 << 24, 1),
            (1, base, 0x221C, 0x3000, 8 << 24, 2), (1, base + 0x3000, 0x331A8, 0x34000, 8 << 24, 3),
            (1, base + 0x37000, 132, 132, 8 << 24, 4), (1, base + 0x38000, 0, 0x4000, 8 << 24, 5)]
    table = b"".join(struct.pack("<8I", kind, 0x1000 * n, place, place, size, memory, flags, 0x1000)
                     for kind, place, size, memory, flags, n in rows)
    head = b"\x7fELF\x01\x01\x01" + bytes(21) + struct.pack("<I", 52) + bytes(10) + struct.pack("<HH", 32, len(rows)) + bytes(6)
    folder.mkdir()
    (folder / "adsp.mdt").write_bytes(head + table + bytes(range(256)) + bytes(64))
    for i, (kind, _, size, _, flags, _) in enumerate(rows):
        if kind == 1 and size:
            (folder / f"adsp.b{i:02}").write_bytes(bytes((i * 7 + n // 9) % 256 for n in range(size)))
    return folder


class ModuleWriter:
    """A sensor module file of the phone's format with made-up contents."""

    def __init__(self):
        self.names, self.data = [], bytearray()

    def add(self, name, value=b""):
        if not isinstance(value, (bytes, bytearray)):
            value = struct.pack(f"<{len(value)}Q", *value)
        self.names.append((name, len(self.data), len(value)))
        self.data += value
        return len(self.names)

    def settings(self, writes):
        rows = []
        for address, values, bytes_, us in writes:
            value, wait = self.add("registerData", values), self.add("delayUs", (us,))
            rows += [0, 0, address, len(values), value, 2, bytes_, 0, int(bool(us)), wait]
        return self.add("regSetting", rows)

    def bytes(self):
        table = b"".join(struct.pack("<Q32s2Q2Q", n + 1, name.encode(), 0, 0, at, size) for n, (name, at, size) in enumerate(self.names))
        head = b"QTI Chromatix Header".ljust(40, b"\0") + b"Parameter Parser V1.3.2 (test)"
        return head.ljust(0xA8, b"\0") + struct.pack("<4Q", 0xC8, len(table), 1, 0xC8 + len(table)) + table + self.data


def module(number, address, up, down, change=lambda driver: None):
    m = ModuleWriter()
    driver = [0] * 104
    m.add("sensorDriverData", driver)
    driver[5], driver[7], driver[8], driver[9], driver[10], driver[11] = address << 1, 2, 2, 0x16, number, 0xFFFFFFFF
    for at, steps in ((13, up), (15, down)):
        driver[at], driver[at + 1] = len(steps), m.add("powerSetting", [x for step in steps for x in step])
    info = m.add("resolutionInfo", (1, 0, 2, 0))
    modes = b""
    for width, height in ((4032, 3024), (2016, 1512)):
        stream = m.add("streamConfiguration", (0, 0x2B, 0, 0, width, height, 10, 1))
        own = m.settings([(0x340, (12,), 1, 0), (0x342, (1, 2), 1, 0), (0x202, (0x1234,), 2, 0)])
        f = [0] * 35
        f[0], f[1], f[2], f[3], f[4], f[8], f[13], f[16], f[20], f[21] = 3, 1, stream, 5880, 3128, 547200000, 4, 14, 3, own
        f[12], = struct.unpack("<Q", struct.pack("<d", 30.012))
        modes += struct.pack("<35Q", *f)
    struct.pack_into("<4Q", m.data, m.names[info - 1][1], 1, 0, 2, m.add("resolutionData", modes))
    m.add("regToRealGain", b"gain....")
    for writes in ([(0x100, (1,), 1, 0)], [(0x100, (0,), 1, 10000)], [(0x104, (1,), 1, 0)], [(0x104, (0,), 1, 0)]):
        m.settings(writes)
    m.add("slaveSettings", (0, 0))
    m.settings([(0x3000, (7,), 1, 0)])
    m.add("initSettings", (0, 1, 0))
    m.settings([(0x136, (24,), 1, 0), (0x137, (0,), 1, 2000)])
    change(driver)
    m.data[:len(driver) * 8] = struct.pack(f"<{len(driver)}Q", *driver)
    return m.bytes()


UP = {0x363: (12, 13, 7, 4, 3, 2, 1, 6, 8, 0), 0x481: (12, 13, 7, 4, 3, 2, 1, 0, 8), 0x520: (12, 13, 3, 2, 1, 8, 0)}


def made_up(number, **change):
    up = [(kind, {0: 24000000, 8: 1}.get(kind, 0), int(kind in (0, 8))) for kind in UP[number]]
    down = [(kind, 0, int(kind in (0, 8))) for kind in reversed(UP[number])]
    return module(number, 0x1A if number == 0x481 else 0x10, up, down, **change)


def tuning(change=None, matrix=(1.5, -0.4, -0.1, -0.2, 1.3, -0.1, 0.1, -0.8, 1.7), points=13):
    m = ModuleWriter()
    same = camera_tuning.SAME
    for name, record, values in (("cc13", camera_tuning.MATRIX, same), ("cc13", camera_tuning.MATRIX, matrix),
                                 ("lsc34", camera_tuning.SHADING, tuple(1 + i / 1000 for i in range(4 * 221)))):
        below = m.add(f"mod_{name}_cct_data", struct.pack(record, 1, 3000, *values) + struct.pack(record, 4000, 9000, *values))
        m.add(f"mod_{name}_aec_data", struct.pack("<f4xf4xf4xf4x2Q", 1, 485, 0, 0, 2, below))
    m.add("refPtV1", b"".join(struct.pack("<f4xf4x", 0.4 + i / 50, 0.8 - i / 50) for i in range(points)))
    if change:
        change(m)
    return camera_sensors.Module(m.bytes())


class TuningTest(unittest.TestCase):
    def test_colours(self):
        m = tuning()
        colour, lens, refs = camera_tuning.matrices(m), camera_tuning.shading(m), camera_tuning.lights(m)
        self.assertAlmostEqual(colour[0][2][1][2][0], 1.5)
        self.assertEqual((len(lens[0][2]), len(lens[0][2][0][2]), len(refs), refs[0][2]), (2, 884, 10, 10000))
        packed = camera_tuning.pack(colour, lens, refs)
        self.assertEqual(packed[:12], b"RWCISP02" + struct.pack("<I", 1))
        self.assertEqual(len(packed), 8 + 4 + 12 + 2 * 44 + 4 + 12 + 2 * (8 + 884 * 4) + 4 + 120)

    def test_refused(self):
        self.assertIsNone(camera_tuning.matrices(tuning(matrix=camera_tuning.SAME)))
        with self.assertRaises(ValueError):
            camera_tuning.matrices(tuning(matrix=(2.0,) * 9))
        with self.assertRaises(ValueError):
            camera_tuning.matrices(tuning(matrix=(float("nan"),) * 9))
        with self.assertRaises(ValueError):
            camera_tuning.lights(tuning(points=12))


class ChipTest(unittest.TestCase):
    def test_who_is_there(self):
        with tempfile.TemporaryDirectory() as td:
            exe = Path(td) / "chips"
            subprocess.run(["clang", "-std=gnu11", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                            "-fno-sanitize-recover=all", ROOT / "tests/chips.c", "-o", exe], check=True)
            self.assertEqual(subprocess.run([exe], stdout=subprocess.PIPE, check=True, text=True).stdout, "CHIPS PASS\n")

    def test_picture(self):
        with tempfile.TemporaryDirectory() as td:
            exe = Path(td) / "capture"
            subprocess.run(["clang", "-std=gnu11", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                            "-fno-sanitize-recover=all", ROOT / "tests/capture.c", "-o", exe], check=True)
            self.assertEqual(subprocess.run([exe], stdout=subprocess.PIPE, check=True, text=True).stdout, "CAPTURE PASS\n")

    def test_live(self):
        with tempfile.TemporaryDirectory() as td:
            exe = Path(td) / "live"
            subprocess.run(["clang", "-std=gnu11", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                            "-fno-sanitize-recover=all", ROOT / "tests/live.c", "-o", exe], check=True)
            self.assertEqual(subprocess.run([exe], stdout=subprocess.PIPE, check=True, text=True).stdout, "LIVE PASS\n")

    def test_flashlight(self):
        with tempfile.TemporaryDirectory() as td:
            exe = Path(td) / "torch"
            subprocess.run(["clang", "-std=gnu11", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                            "-fno-sanitize-recover=all", ROOT / "tests/torch.c", "-o", exe], check=True)
            self.assertEqual(subprocess.run([exe], stdout=subprocess.PIPE, check=True, text=True).stdout, "TORCH PASS\n")

    def test_amplifiers(self):
        with tempfile.TemporaryDirectory() as td:
            exe = Path(td) / "amps"
            subprocess.run(["clang", "-std=gnu11", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                            "-fno-sanitize-recover=all", ROOT / "tests/amps.c", "-o", exe], check=True)
            self.assertEqual(subprocess.run([exe], stdout=subprocess.PIPE, check=True, text=True).stdout, "AMPS PASS\n")

    def test_what_phone_usb_may_ask(self):
        with tempfile.TemporaryDirectory() as td:
            source = Path(td) / "ask.c"
            source.write_text("""#include <assert.h>
#include "coral_media.h"
int main(void) {
    assert(coral_media_value("audio", 11) == 11 && coral_media_value("audio", 12) == -1 && coral_media_value("audio", -1) == -1);
    assert(coral_media_value("sound", 4) == 0x104 && coral_media_value("sound", 6) == 0x106 && coral_media_value("sound", 7) == -1 && coral_media_value("camera", 11) == 0x20b && coral_media_value("camera", 12) == -1);
    assert(coral_media_value("loud", 30) == 0x61e && coral_media_value("loud", 103) == -1);
    assert(coral_media_value("chips", 2) == 0x302 && coral_media_value("port", 255) == 0x4ff && coral_media_value("port", 256) == -1);
    assert(coral_media_value("cache", 1) == 0x701 && coral_media_value("cache", 3) == -1);
    assert(coral_media_value("speaker", 1) == -1 && coral_media_value("", 0) == -1);
}
""")
            subprocess.run(["clang", "-Wall", "-Werror", "-Wno-unused-function", f"-I{ROOT}/drivers", source, "-o", Path(td) / "ask"], check=True)
            subprocess.run([Path(td) / "ask"], check=True)


class CameraTest(unittest.TestCase):
    def test_sensor_files(self):
        s = camera_sensors.sensor(made_up(0x363), 0x363, 0x10)
        self.assertEqual([m["width"] for m in s["modes"]], [4032, 2016])
        self.assertEqual(s["modes"][0]["writes"], [(0x340, 12, 2, 1, 0), (0x342, 1, 2, 1, 0), (0x342, 2, 2, 1, 0), (0x202, 0x1234, 2, 2, 0)])
        self.assertEqual((s["lists"]["on"], s["lists"]["off"]), ([(0x100, 1, 2, 1, 0)], [(0x100, 0, 2, 1, 10000)]))
        self.assertEqual([w[0] for w in s["lists"]["init"]], [0x136, 0x137])
        self.assertEqual(s["up"][0], (12, 0, 0))
        good = made_up(0x363)
        for bad in (good[:-1], b"x" + good[1:], good.replace(b"V1.3", b"V3.0"), good[:0xB0] + b"\x01" + good[0xB1:]):
            with self.assertRaises(ValueError):
                camera_sensors.sensor(bad, 0x363, 0x10)
        for field, value in ((5, 0xC8), (7, 1), (10, 0x364), (13, 13)):
            with self.subTest(field=field), self.assertRaises((ValueError, KeyError)):
                camera_sensors.sensor(made_up(0x363, change=lambda d: d.__setitem__(field, value)), 0x363, 0x10)
        with tempfile.TemporaryDirectory() as td:
            (Path(td) / "com.qti.sensormodule.metric_imx363.bin").write_bytes(good)
            with self.assertRaises(ValueError):
                camera_sensors.load(Path(td))

    def test_power_and_id(self):
        found = [(name, camera_sensors.sensor(made_up(number), number, address)) for name, number, address, _ in camera_sensors.SENSORS]
        with tempfile.TemporaryDirectory() as td:
            (Path(td) / "coral_camera_tables.h").write_text(camera_sensors.header(found))
            exe = Path(td) / "camera"
            subprocess.run(["clang", "-std=gnu11", "-O1", "-g", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                            "-fno-sanitize-recover=all", f"-I{td}", ROOT / "tests/camera.c", "-o", exe], check=True)
            self.assertEqual(subprocess.run([exe], stdout=subprocess.PIPE, check=True, text=True).stdout, "CAMERA PASS\n")


@unittest.skipUnless((COMMON / "drivers/board/adsp.c").is_file() or "HAKIOS" in os.environ, "needs HakiOS common (HAKIOS)")
class DriverTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory()
        cls.at = Path(cls.temp.name)
        tree = subprocess.run(["git", "-C", COMMON, "archive", SHA, "drivers/board", "include/board", "workbench/cmd_db_image.h"],
                              stdout=subprocess.PIPE, check=True).stdout
        subprocess.run(["tar", "-x", "-C", cls.at], input=tree, check=True)
        for patch in sorted((ROOT / "patches").glob("*.patch")):
            if " b/drivers/board/" in patch.read_text():
                subprocess.run(["git", "apply", "--whitespace=nowarn", "--include=drivers/board/*", patch], cwd=cls.at, check=True)
        # Of the kernel's headers only the drivers' own are real. The rest is kernel_shim.h, which still gets the Mac's.
        empty = "#ifndef SHIM_READY\n#include_next <{}>\n#endif\n"
        stub = cls.at / "stub"
        for source in (cls.at / "drivers/board").glob("*.[ch]"):
            for name in re.findall(r"^#include <([\w./]+)>", source.read_text(), re.M):
                path = stub / name
                path.parent.mkdir(parents=True, exist_ok=True)
                own = cls.at / "include" / name.replace("sys/board/", "board/")
                path.write_text(own.read_text() if name.startswith("sys/board/") and own.is_file() else empty.format(name))
        (stub / "board").symlink_to(cls.at / "drivers/board")

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def build(self, name, *profile, extra=()):
        (self.at / "coral_ufs_profile.h").write_text("".join(f"#define {line}\n" for line in profile))
        exe = self.at / name
        subprocess.run([*CLANG, "-include", ROOT / "tests/kernel_shim.h", f"-I{self.at}", f"-I{self.at}/stub",
                        "-iquote", ROOT / "drivers", "-iquote", self.at / "drivers/board", "-iquote", self.at / "workbench", *extra,
                        ROOT / f"tests/{name}.c", "-o", exe], check=True)
        return exe

    def test_audio_dsp(self):
        found = adsp_firmware.files(firmware(self.at / "fw"))
        table, image = adsp_firmware.pack(found)
        head = found[0][1]
        (self.at / "coral_adsp_image.h").write_text(
            "#pragma once\n#include \"coral_unpack.h\"\nstatic const struct coral_packed_file coral_adsp_files[]={\n" +
            "".join(f'{{"{n}",{a}u,{p}u,{b}u,{s}u}},\n' for n, a, p, b, s in table) + "};\n" +
            f"static const uint8_t coral_adsp_image[]={{{','.join(map(str, image))}}};\n" +
            f"static const uint8_t fw_header[]={{{','.join(map(str, head))}}};\n")
        self.run_cases("adsp", "ADSP", "CORAL_AUDIO 1")

    def run_cases(self, name, word, *profile):
        """One process a case of the enum called fault: the drivers keep their state in statics."""
        exe = self.build(name, *profile)
        cases = re.search(r"enum \{ GOOD,([^}]*)\} fault;", (ROOT / f"tests/{name}.c").read_text())[1].count(",") + 2
        runs = [subprocess.Popen([exe, str(n)], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True) for n in range(cases)]
        for n, run in enumerate(runs):
            with self.subTest(case=n):
                out, err = run.communicate(timeout=120)
                self.assertEqual(out, f"{word} PASS {n}\n", err[-6000:])

    def test_sound(self):
        self.run_cases("sound", "SOUND", "CORAL_AUDIO 1")

    def test_without_the_switch(self):
        """Nothing of it is in a kernel that was not asked for it."""
        (self.at / "coral_ufs_profile.h").write_text("#define CORAL_AUDIO 0\n#define CORAL_CAMERA 0\n#define CORAL_CHIPS 0\n")
        for name in ("coral_audio.c", "coral_sound.c", "coral_camera.c", "coral_chips.c"):
            text = subprocess.run(["clang", "-E", "-P", f"-I{self.at}", ROOT / "drivers" / name],
                                  stdout=subprocess.PIPE, check=True).stdout
            self.assertEqual(text.strip(), b"", name)


class FirmwareTest(unittest.TestCase):
    def test_packing(self):
        with tempfile.TemporaryDirectory() as td:
            folder = firmware(Path(td) / "fw")
            found = adsp_firmware.files(folder)
            self.assertEqual([name for name, _ in found], ["adsp.mdt", "adsp.b02", "adsp.b03", "adsp.b04"])
            table, image = adsp_firmware.pack(found)
            self.assertLess(len(image), sum(len(data) for _, data in found))
            for (name, at, packed, size, total), (_, data) in zip(table, found):
                self.assertEqual(adsp_firmware.unpack(image[at:at + packed], size), data)
                self.assertEqual(adsp_firmware.check(data), total)
            with self.assertRaises((ValueError, IndexError)):
                adsp_firmware.unpack(image[:table[0][2] - 3], len(found[0][1]))
            good = (folder / "adsp.mdt").read_bytes()
            for field, value in ((3, adsp_firmware.MEMORY - 8), (3, adsp_firmware.MEMORY + 4), (4, 0x4000), (5, 0x01E00001)):
                bad = bytearray(good)
                struct.pack_into("<I", bad, 52 + 32 * 2 + 4 * field, value)
                (folder / "adsp.mdt").write_bytes(bad)
                with self.subTest(field=field, value=value), self.assertRaises(ValueError):
                    adsp_firmware.files(folder)
            (folder / "adsp.mdt").write_bytes(good)
            (folder / "adsp.b03").write_bytes(b"short")
            with self.assertRaises(ValueError):
                adsp_firmware.files(folder)


class FocusTest(unittest.TestCase):
    def test_on_a_made_up_lens(self):
        with tempfile.TemporaryDirectory() as td:
            subprocess.run(["cc", "-Wall", "-Wextra", "-Werror", "-O2", ROOT / "tests/focus.c", "-lm", "-o", f"{td}/focus"], check=True)
            self.assertIn("FOCUS PASS", subprocess.run([f"{td}/focus"], stdout=subprocess.PIPE, text=True).stdout)


class MergeTest(unittest.TestCase):
    def test_frames_of_a_known_picture(self):
        # On one core and on several, which must not make a difference
        for flags in (["-O2"], ["-O2", "-DMERGE_ALONE"], ["-O1", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=all"],
                      ["-O1", "-g", "-fsanitize=thread"]):
            with tempfile.TemporaryDirectory() as td:
                subprocess.run(["clang", "-Wall", "-Wextra", "-Werror", *flags, ROOT / "tests/merge.c", "-lm", "-o", f"{td}/merge"], check=True)
                self.assertIn("MERGE PASS", subprocess.run([f"{td}/merge"], stdout=subprocess.PIPE, check=True, text=True).stdout)


COMMON = LAB / "hakios-dev"


@unittest.skipUnless(sys.platform == "darwin" and (COMMON / ".git").exists() and
                     not subprocess.run(["xcrun", "-sdk", "macosx", "metal", "--version"], capture_output=True).returncode,
                     "needs a Mac's GPU, the Metal Toolchain and the pinned checkout")
class PictureTest(unittest.TestCase):
    def test_colours_on_the_gpu(self):
        with tempfile.TemporaryDirectory() as td:
            work = Path(td)
            names = ["components/camera/src/" + n for n in ("camera_device.c", "camera_isp.c", "camera_isp.h", "inject_capture.c")]
            for name in names + ["userland/userland/src/board/camera.h"]:
                (work / name).parent.mkdir(parents=True, exist_ok=True)
                (work / name).write_bytes(subprocess.check_output(["git", "-C", COMMON, "show", f"af2c28996adea7dabcc63fe323a8170e1e8b9dd3:{name}"]))
            subprocess.run(["git", "apply", "--no-index", ROOT / "user/camera.patch"], cwd=work, check=True)
            mac = ["xcrun", "-sdk", "macosx"]
            subprocess.run([*mac, "metal", "-std=macos-metal2.4", "-O2", "-Wall", "-Werror", "-c", ROOT / "user/camera.metal", "-o", work / "c.air"], check=True)
            subprocess.run([*mac, "metallib", work / "c.air", "-o", work / "c.metallib"], check=True)
            subprocess.run([sys.executable, "-B", ROOT / "tools/metallib_header.py", work / "c.metallib", work / "camera_metallib.h", "camera_metallib"], check=True)
            src = work / "components/camera/src"
            subprocess.run([*mac, "clang", "-Wall", "-Wextra", "-Werror", "-Wno-deprecated-declarations", "-O1", "-fobjc-arc", "-I", work, "-I", src,
                            "-I", ROOT / "user", *(x for n in ("Foundation", "Metal", "CoreVideo", "IOSurface", "CoreGraphics", "ImageIO", "VideoToolbox")
                                                   for x in ("-framework", n)),
                            ROOT / "tools/camera_try.m", ROOT / "user/camera_gpu.m", src / "camera_isp.c", "-o", work / "camera-try"], check=True)
            self.assertEqual(subprocess.run([work / "camera-try", "test"], stdout=subprocess.PIPE, text=True).stdout, "CAMERA GPU PASS\n")


if __name__ == "__main__":
    unittest.main()
