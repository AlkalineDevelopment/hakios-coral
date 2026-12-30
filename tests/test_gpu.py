#!/usr/bin/env python3
"""Check the Adreno survey's gates, the tree comparison and the driver on the host.

The tree here is synthetic: names and numbers from Google's SM8150 v2 and floral
sources, no Google file. Set CORAL_LAB to add the pinned libfdt and factory tree."""

import copy
import hashlib
import os
import platform
import re
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
LAB = Path(os.environ.get("CORAL_LAB", "~/Developer/coral-lab")).expanduser().resolve()
sys.path.insert(0, str(ROOT / "tools"))
import gpu_firmware  # noqa: E402
import firmware_pack  # noqa: E402
import slpi_firmware  # noqa: E402
CORE, LEVELS, GMU, SMMU, STREAMS, ZAP, CLOCK, SWITCH, RPMH, POOL = (1 << i for i in range(10))

# Every fixed reservation on this phone, from the base tree and the floral overrides.
FIXED = {
    "hyp_mem": (0x85700000, 0x600000), "xbl_aop_mem": (0x85E00000, 0x140000),
    "smem": (0x86000000, 0x200000), "removed_regions": (0x86200000, 0x3F00000),
    "camera_region": (0x8B700000, 0x500000), "pil_wlan_fw_region": (0x8BC00000, 0x180000),
    "pil_npu_region": (0x8BD80000, 0x80000), "pil_adsp_region": (0x8BE00000, 0x1E00000),
    "modem_region": (0x8DC00000, 0xB400000), "pil_video_region": (0x99000000, 0x500000),
    "cdsp_regions": (0x99500000, 0x1400000), "pil_ipa_fw_region": (0x9A900000, 0x10000),
    "pil_ipa_gsi_region": (0x9A910000, 0x5000), "pil_gpu_region": (0x9A915000, 0x2000),
    "pil_spss_region": (0x9AA00000, 0x100000), "pil_slpi_region": (0x9AB00000, 0x1800000),
    "cont_splash_region": (0x9C400000, 0x2400000), "disp_rdump_region": (0x9C400000, 0x2400000),
    "qseecom_region": (0x9E800000, 0x1400000), "debug_info@A47EF000": (0xA47EF000, 0x10000),
    "ramoops_region@A47FF000": (0xA47FF000, 0x200000), "alt_ramoops_region@A49FF000": (0xA49FF000, 0x200000),
    "ramoops_meta_region@0xA4BFF000": (0xA4BFF000, 0x1000), "ramdumplog_region@0xa4c00000": (0xA4C00000, 0x10000),
    "pil_faceauth_fw_mem@a8800000": (0xA8800000, 0x2000000),
    "pil_faceauth_fw_mem@aa800000": (0xAA800000, 0x2000000),
}


def cells(*v):
    return struct.pack(f">{len(v)}I", *v)


def text(*v):
    return b"".join(s.encode() + b"\0" for s in v)


def dtb(root, reserve=()):
    """A flattened tree from nested dictionaries. Dictionaries are nodes."""
    strings, body = bytearray(), bytearray()

    def pad(b):
        return b + bytes(-len(b) % 4)

    def node(name, d):
        body.extend(cells(1) + pad(name.encode() + b"\0"))
        for k, v in d.items():
            if not isinstance(v, dict):
                at = strings.find(k.encode() + b"\0")
                if at < 0:
                    at = len(strings)
                    strings.extend(k.encode() + b"\0")
                body.extend(cells(3, len(v), at) + pad(v))
        for k, v in d.items():
            if isinstance(v, dict):
                node(k, v)
        body.extend(cells(2))

    node("", root)
    body.extend(cells(9))
    rsv = b"".join(struct.pack(">QQ", *r) for r in (*reserve, (0, 0)))
    start = 40 + len(rsv)
    size = start + len(body) + len(strings)
    head = cells(0xD00DFEED, size, start, start + len(body), 40, 17, 16, 0, len(strings), len(body))
    return head + rsv + bytes(body) + bytes(strings)


def powers(which):
    rows = [675000000, 585000000, 499200000, 427000000, 345000000, 257000000, 0][1 - which:]
    return {"qcom,speed-bin": cells(which),
            **{f"qcom,gpu-pwrlevel@{i}": {"reg": cells(i), "qcom,gpu-freq": cells(hz)}
               for i, hz in enumerate(rows)}}


def tree():
    region = {k: {"no-map": b"", "reg": cells(0, a, 0, n)} for k, (a, n) in FIXED.items()}
    region["adsp_region"] = {"compatible": text("shared-dma-pool"), "size": cells(0, 0x1000000)}
    return {
        "reserved-memory": region,
        "soc": {
            "qcom,kgsl-hyp": {"compatible": text("qcom,pil-tz-generic"), "qcom,pas-id": cells(13),
                              "qcom,firmware-name": text("a640_zap")},
            "qcom,kgsl-3d0@2C00000": {
                "compatible": text("qcom,kgsl-3d0", "qcom,kgsl-3d"), "status": text("ok"),
                "reg": cells(0x2C00000, 0x40000, 0x2C61000, 0x800, 0x6900000, 0x44000, 0x780000, 0x6FFF),
                "interrupts": cells(0, 300, 0), "qcom,chipid": cells(0x6040001),
                "qcom,highest-bank-bit": cells(15), "qcom,ubwc-mode": cells(3),
                "qcom,gpu-speed-bin": cells(0x4130, 0xE0000000, 29),
                "qcom,gpu-pwrlevel-bins": {f"qcom,gpu-pwrlevels-{i}": powers(i) for i in range(2)},
            },
            "qcom,kgsl-iommu@0x02CA0000": {
                "gfx3d_user": {"iommus": cells(9, 0, 0x401)}, "gfx3d_secure": {"iommus": cells(9, 2, 0x400)},
            },
            "qcom,gmu@0x2C6A000": {
                "compatible": text("qcom,gpu-gmu"),
                "reg": cells(0x2C6A000, 0x30000, 0xB290000, 0x10000, 0xB490000, 0x10000),
                "interrupts": cells(0, 304, 0, 0, 305, 0),
                "gmu_user": {"iommus": cells(9, 4, 0x400)}, "gmu_kernel": {"iommus": cells(9, 5, 0x400)},
            },
            "kgsl-smmu@0x02ca0000": {
                "compatible": text("qcom,qsmmu-v500"), "reg": cells(0x2CA0000, 0x10000, 0x2CC2000, 0x20),
                "#iommu-cells": cells(2), "phandle": cells(9), "gfx_0_tbu@0x2cc5000": {},
            },
            "qcom,gpucc": {"compatible": text("qcom,gpucc-sm8150", "syscon"), "reg": cells(0x2C90000, 0x9000)},
            "qcom,gdsc@0x2c9106c": {"regulator-name": text("gpu_cx_gdsc"), "reg": cells(0x2C9106C, 4)},
            "qcom,gdsc@0x2c9100c": {"regulator-name": text("gpu_gx_gdsc"), "reg": cells(0x2C9100C, 4)},
            "syscon@0x2c91540": {"compatible": text("syscon"), "reg": cells(0x2C91540, 4)},
        },
    }


class GpuTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.tmp.cleanup)
        cls.dir = Path(cls.tmp.name)
        cls.fdt = LAB / "refs/dtc/libfdt"
        real = [cls.fdt / f for f in ("fdt.c", "fdt_ro.c", "fdt_check.c")]
        cls.pinned = all(p.is_file() for p in real)
        cls.exe = cls.dir / "gpu"
        subprocess.run([
            "clang", "-std=gnu11", "-O1", "-Wall", "-Wextra", "-Werror",
            "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
            f"-I{cls.fdt if cls.pinned else ROOT / 'tests/fdt'}",
            ROOT / "tests/gpu.c", ROOT / "loader/gpu_nodes.c", *(real if cls.pinned else ()), "-o", cls.exe,
        ], check=True)

    def nodes(self, edit=None, flags="", reserve=()):
        t = copy.deepcopy(tree())
        if edit:
            edit(t)
        path = self.dir / "case.dtb"
        path.write_bytes(dtb(t, reserve))
        out = subprocess.run([self.exe, path, *([flags] if flags else [])],
                             check=True, capture_output=True, text=True)
        return tuple(map(int, out.stdout.split()))

    def test_register_gates(self):
        subprocess.run([self.exe], check=True)

    def test_reviewed_tree(self):
        self.assertEqual(len(FIXED), 26)
        self.assertEqual(self.nodes(), (0, 330))
        self.assertEqual(self.nodes(flags="t"), (RPMH, 330))
        self.assertEqual(self.nodes(flags="r"), (POOL, 0))

    def test_each_property_is_compared(self):
        core, gmu, smmu = "qcom,kgsl-3d0@2C00000", "qcom,gmu@0x2C6A000", "kgsl-smmu@0x02ca0000"
        for node, key, value, want in (
            (core, "qcom,chipid", cells(0x6040000), CORE), (core, "status", text("disabled"), CORE),
            (core, "reg", cells(0x2C00000, 0x40000), CORE), (core, "interrupts", cells(0, 301, 0), CORE),
            (core, "qcom,highest-bank-bit", cells(14), CORE), (core, "qcom,ubwc-mode", cells(2), CORE),
            (core, "qcom,gpu-speed-bin", cells(0x4130, 0x60000000, 29), CORE),
            (core, "compatible", text("qcom,kgsl-3d"), CORE),
            (gmu, "reg", cells(0x2C6A000, 0x30000, 0xB280000, 0x10000, 0xB480000, 0x10000), GMU),
            (gmu, "interrupts", cells(0, 304, 0), GMU), (gmu, "status", text("disabled"), GMU),
            (smmu, "reg", cells(0x2CA0000, 0x10000), SMMU), (smmu, "compatible", text("qcom,smmu-v2"), SMMU),
            (smmu, "phandle", cells(8), STREAMS), (smmu, "#iommu-cells", cells(1), STREAMS),
            ("qcom,kgsl-hyp", "qcom,pas-id", cells(14), ZAP),
            ("qcom,kgsl-hyp", "qcom,firmware-name", text("a640_zap2"), ZAP),
            ("qcom,gpucc", "reg", cells(0x2C90000, 0x8000), CLOCK),
            ("qcom,gdsc@0x2c9106c", "reg", cells(0x2C9100C, 4), SWITCH),
            ("qcom,gdsc@0x2c9100c", "regulator-name", text("gpu_cx_gdsc"), SWITCH),
            ("syscon@0x2c91540", "reg", cells(0x2C91508, 4), SWITCH),
        ):
            with self.subTest(node=node, key=key):
                self.assertEqual(self.nodes(lambda t: t["soc"][node].__setitem__(key, value))[0], want)

    def test_missing_nodes(self):
        for node, want in (("qcom,kgsl-3d0@2C00000", CORE | LEVELS), ("qcom,gmu@0x2C6A000", GMU | STREAMS),
                           ("kgsl-smmu@0x02ca0000", SMMU | STREAMS), ("qcom,kgsl-hyp", ZAP),
                           ("qcom,gpucc", CLOCK), ("qcom,gdsc@0x2c9106c", SWITCH),
                           ("qcom,kgsl-iommu@0x02CA0000", STREAMS)):
            with self.subTest(node=node):
                self.assertEqual(self.nodes(lambda t: t["soc"].pop(node))[0], want)
        self.assertEqual(self.nodes(lambda t: t.pop("soc")), (1023, 0))
        self.assertEqual(self.nodes(lambda t: t.pop("reserved-memory")), (1023, 0))

    def test_power_levels(self):
        def bins(t):
            return t["soc"]["qcom,kgsl-3d0@2C00000"]["qcom,gpu-pwrlevel-bins"]
        for edit in (
            lambda t: bins(t).pop("qcom,gpu-pwrlevels-1"),
            lambda t: bins(t)["qcom,gpu-pwrlevels-0"].__setitem__("qcom,speed-bin", cells(1)),
            lambda t: bins(t)["qcom,gpu-pwrlevels-0"]["qcom,gpu-pwrlevel@0"].__setitem__("qcom,gpu-freq", cells(600000000)),
            lambda t: bins(t)["qcom,gpu-pwrlevels-1"].pop("qcom,gpu-pwrlevel@6"),
        ):
            self.assertEqual(self.nodes(edit)[0], LEVELS)

    def test_secure_image_region(self):
        def move(name, value):
            return lambda t: t["reserved-memory"][name].__setitem__("reg", value)
        # The base tree's address, before Google moves it.
        self.assertEqual(self.nodes(move("pil_gpu_region", cells(0, 0x98715000, 0, 0x2000)))[0], ZAP)
        self.assertEqual(self.nodes(lambda t: t["reserved-memory"]["pil_gpu_region"].pop("no-map"))[0], ZAP)
        self.assertEqual(self.nodes(lambda t: t["reserved-memory"].pop("pil_gpu_region"))[0], ZAP)

        def twice(t):
            t["reserved-memory"]["pil_gpu_region@1"] = t["reserved-memory"]["pil_gpu_region"]
        self.assertEqual(self.nodes(twice)[0], ZAP)

        def unit(t):
            t["reserved-memory"]["pil_gpu_region@9a915000"] = t["reserved-memory"].pop("pil_gpu_region")
        self.assertEqual(self.nodes(unit), (0, 330))

    def test_pool_conflicts(self):
        ranges = ((0xAC800000, 0xBC800000), (0x9FC00000, 0xA4600000), (0xBC800000, 0xBCC00000))
        def region(a, n):
            return lambda t: t["reserved-memory"].__setitem__("extra", {"reg": cells(0, a, 0, n)})
        for start, end in ranges:
            for a, n in ((start, 1), (end - 1, 1), (start - 4096, 4097), (start - 4096, end - start + 8192)):
                with self.subTest(a=hex(a)):
                    self.assertEqual(self.nodes(region(a, n)), (POOL, 0))
                    self.assertEqual(self.nodes(reserve=((a, n),))[0] & POOL, POOL)
        # Exclusive ends and the gaps on either side.
        self.assertEqual(self.nodes(region(0xBCC00000, 4096)), (0, 330))
        self.assertEqual(self.nodes(region(0xA4600000, 4096)), (0, 330))
        for a, n in ((0xFFFFFFFF, 0), (0xAC000000, 0)):
            self.assertEqual(self.nodes(region(a, n)), (POOL, 0))
        self.assertEqual(self.nodes(lambda t: t["reserved-memory"].__setitem__(
            "extra", {"reg": cells(0, 0xB0000000, 0)}))[0] & POOL, POOL)

    def test_driver_model(self):
        """Every stage and failure, tables, addresses, messages, heat, limits and withdrawal."""
        exe = self.dir / "core"
        subprocess.run(["clang", "-std=gnu11", "-O1", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                        "-fno-sanitize-recover=all", ROOT / "tests/gpu_core.c", "-o", exe], check=True)
        out = subprocess.run([exe], check=True, capture_output=True, text=True, timeout=120)
        self.assertEqual(out.stdout, "GPU core PASS\n")

    def test_sensor_firmware(self):
        """Segments inside the processor's memory, in order and as long as the header says."""
        base = slpi_firmware.MEMORY
        good = [(0, 0, 0, 0, 0), (0, 0, 40, 40, 2 << 24), (1, base, 5, 16, 0), (1, base + 4096, 0, 4096, 0), (1, base + 8192, 33, 33, 0)]

        def write(rows, name, cut=0):
            folder = self.dir / name
            folder.mkdir()
            table = b"".join(struct.pack("<8I", k, 0, 0, at, size, memory, flags, 0) for k, at, size, memory, flags in rows)
            head = b"\x7fELF\1\1".ljust(28, b"\0") + struct.pack("<I", 52)
            (folder / "slpi.mdt").write_bytes(head.ljust(44, b"\0") + struct.pack("<H", len(rows)) + bytes(6) + table + bytes(40))
            for i, row in enumerate(rows):
                (folder / f"slpi.b{i:02}").write_bytes(bytes([i]) * (row[2] - cut))
            return folder

        found = slpi_firmware.files(write(good, "good"))
        self.assertEqual([x[0] for x in found], ["slpi.mdt", "slpi.b02", "slpi.b04"])
        table, image = slpi_firmware.pack(found)
        for (name, at, packed, size, _), (_, data) in zip(table, found):
            self.assertEqual((at % 16, size, firmware_pack.unpack(image[at:at + packed], size)), (0, len(data), data), name)
        self.assertEqual(len(slpi_firmware.digest(found)), 64)
        for n, row in enumerate(((1, base - 16, 5, 16, 0), (1, base + 4095, 5, 16, 0), (1, base + slpi_firmware.MEMORY_BYTES - 8, 5, 16, 0),
                                 (1, base + 8192, 34, 33, 0))):
            with self.assertRaises(ValueError):
                slpi_firmware.files(write(good[:4] + [row], f"bad{n}"))
        with self.assertRaises(ValueError):
            slpi_firmware.files(write(good, "short", 1))

    def test_pool(self):
        """Buffers below iOS's memory: random ones never overlap, cross a bank or get lost."""
        exe = self.dir / "pool"
        subprocess.run(["clang", "-std=gnu11", "-O1", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                        "-fno-sanitize-recover=all", ROOT / "tests/pool.c", "-o", exe], check=True)
        out = subprocess.run([exe], check=True, capture_output=True, text=True, timeout=120)
        self.assertEqual(out.stdout, "pool PASS\n")

    @unittest.skipUnless(platform.machine() in ("arm64", "aarch64"), "the file has Arm barriers")
    def test_kernel_file(self):
        """coral_adreno.c itself: start, refusal, hang, recovery, heat and the way back to software."""
        fake = self.dir / "kernel"
        source = (ROOT / "drivers/coral_adreno.c").read_text()
        own = {p.name for p in (ROOT / "drivers").iterdir()}
        for name in re.findall(r'(?m)^#include [<"]([^>"]+)[>"]', source):
            if name not in own:
                (fake / name).parent.mkdir(parents=True, exist_ok=True)
                (fake / name).write_text("")
        exe = self.dir / "glue"
        subprocess.run(["clang", "-std=gnu11", "-O1", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function",
                        "-Wno-pointer-to-int-cast", "-Wno-int-to-pointer-cast", "-Wno-gnu-folding-constant",
                        "-fsanitize=address,undefined", "-fno-sanitize-recover=all", f"-I{fake}",
                        ROOT / "tests/gpu_glue.c", "-o", exe], check=True)
        out = subprocess.run([exe], check=True, capture_output=True, text=True, timeout=120)
        self.assertTrue(out.stdout.endswith("GPU kernel file PASS\n"))

    def test_firmware_layout(self):
        def block(address, size, fill=b"\1"):
            return struct.pack("<4I", address, size, 0, 0) + fill * size
        good = block(0, 16) + block(0x43FE0, 16) + block(0x57000, 8)
        self.assertEqual(gpu_firmware.gmu_blocks(good), [(0, 16), (0x43FE0, 16), (0x57000, 8)])
        for bad in (b"", good[:-1], block(4, 8), good + block(0x80000, 4), good + block(0x3FFC, 8),
                    good + block(0x43FFC, 8), good + block(0x10000, 6), good + struct.pack("<4I", 0, 0, 0, 0)):
            with self.assertRaises((ValueError, struct.error)):
                gpu_firmware.gmu_blocks(bad)

        def meta(**k):
            v = {"physical": 0x5000, "size": 8, "memory": 8, "flags": 0x8000007} | k
            head = bytearray(52)
            head[:5] = b"\x7fELF\x01"
            struct.pack_into("<I", head, 0x1C, 52)
            struct.pack_into("<HH", head, 0x2A, 32, 3)
            return bytes(head) + struct.pack("<8I", *[0] * 8) + struct.pack("<8I", 0, 0, 0, 0, 0, 0, 2 << 24, 0) + \
                struct.pack("<8I", 1, 0, 0, v["physical"], v["size"], v["memory"], v["flags"], 0)
        gpu_firmware.zap_segment(meta(), bytes(8))
        for bad in (meta(flags=7), meta(size=12), meta(memory=0x2004), meta(memory=4), meta(flags=0xA000007)):
            with self.assertRaises(ValueError):
                gpu_firmware.zap_segment(bad, bytes(8))

    def test_pinned_firmware(self):
        path = LAB / "private/google/gpu-fw"
        if not path.is_dir():
            self.skipTest("needs this phone's own firmware")
        raw = gpu_firmware.load(path)
        header = self.dir / "image.h"
        gpu_firmware.write(raw, header)
        source, exe = self.dir / "image.c", self.dir / "image"
        source.write_text(f'#include <stdio.h>\n#include "{ROOT}/drivers/coral_gpu_core.h"\n#include "image.h"\n'
                          "int main(void) { const struct coral_gpu_image *m=&coral_gpu_files;"
                          "fwrite(m->gmu,1,m->gmu_bytes,stdout); fwrite(m->sqe,1,m->sqe_bytes,stdout);"
                          "fwrite(m->zap_meta,1,m->zap_meta_bytes,stdout); fwrite(m->zap,1,m->zap_bytes,stdout); }")
        subprocess.run(["clang", "-std=gnu11", source, "-o", exe], check=True)
        out = subprocess.run([exe], check=True, capture_output=True).stdout
        self.assertEqual(hashlib.sha256(out).digest(), hashlib.sha256(b"".join(raw.values())).digest())
        for name in raw:
            with tempfile.TemporaryDirectory() as d:
                for other, data in raw.items():
                    (Path(d) / other).write_bytes(data[:-1] + b"\0" if other == name and data[-1] else
                                                  data[:-1] + b"\1" if other == name else data)
                with self.assertRaisesRegex(ValueError, name.replace(".", r"\.")):
                    gpu_firmware.load(Path(d))

    def test_factory_tree(self):
        path = LAB / "private/google/coral10-fixture.dtb"
        if not self.pinned or not path.is_file():
            self.skipTest("needs the pinned libfdt and the lab's factory tree")
        out = subprocess.run([self.exe, path], check=True, capture_output=True, text=True)
        self.assertEqual(out.stdout.split(), ["0", "330"])


if __name__ == "__main__":
    unittest.main()
