#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""The shared cache rewrite: word rules, table bounds and a synthetic restore.

The last part needs the pinned HakiOS checkout for pacstrip and its APFS
tools, in $HAKIOS or $CORAL_LAB/hakios-dev. No Apple files are used.
"""
import hashlib
import json
import os
from pathlib import Path
import random
import re
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import cache_rewrite
import ios_checks

LAB = Path(os.environ.get("CORAL_LAB", Path.home() / "Developer/coral-lab"))
COMMON = Path(os.environ.get("HAKIOS", LAB / "hakios-dev"))
FLAGS = ["clang", "-std=gnu11", "-Wall", "-Wextra", "-Werror"]
SAFE = ["-O1", "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=all"]
PAGE = 16384
CRYPTO = "/usr/lib/system/libcorecrypto.dylib"
MAIN = "dyld_shared_cache_arm64e"


def run(*args, **kwargs):
    return subprocess.run([str(a) for a in args], cwd=ROOT, check=True, **kwargs)


# One encoding of every class that pacstrip rewrites, random operands, and
# words it has to leave: hint PAC, far LDRAA, RCPC2 offsets, FJCVTZS, SB.
def pac(rng):
    r = rng.randrange
    return rng.choice((
        0xD65F0BFF | r(2) << 10, 0xD71F0800 | r(2048), 0xD73F0800 | r(2048),
        0xD61F081F | r(64) << 5, 0xD63F081F | r(64) << 5, 0xDAC10000 | r(8192),
        0xDAC123E0 | r(8) << 10 | r(32), 0xDAC143E0 | r(2) << 10 | r(32),
        0x9AC03000 | r(32) << 16 | r(1024),
        0xF8200400 | r(2) << 23 | r(512) << 12 | r(1024),
        0xF8600400 | r(2) << 23 | r(480, 512) << 12 | r(1024),
        0xF8200C00 | r(2) << 23 | r(32) << 12 | r(1024),
        0x19000000 | r(4) << 30 | r(2) << 22 | r(1024)))


def leave(rng):
    r = rng.randrange
    return rng.choice((0xD503237F, 0xD50323FF, 0xF8600400 | r(480) << 12 | r(1024),
                       0xF8200C00 | r(32, 480) << 12 | r(1024), 0x19400000 | r(1, 512) << 12 | r(1024),
                       0x1E7E0000 | r(1024), 0xD50330FF, 0xDAC12000 | r(31) << 5 | r(32)))


def code(rng, size):
    words = []
    for _ in range(size // 4):
        kind = rng.random()
        words.append(pac(rng) if kind < .1 else leave(rng) if kind < .15 else
                     0xD65F03C0 if kind < .2 else 0x91000000 | rng.randrange(1 << 22))
    return struct.pack(f"<{len(words)}I", *words)


def signed(data):
    """Append an ad hoc signature with one SHA-256 CodeDirectory."""
    data = bytearray(data)
    data += bytes(-len(data) % PAGE)
    pages = len(data) // PAGE
    # The fourth hash crosses a 4 KiB page, so also an extent in one test.
    ident = b"com.example.cache".ljust(3973 - 88, b"\0")
    first = 88 + len(ident)
    cd = struct.pack(">9I4BI", 0xFADE0C02, first + 32 * pages, 0x20400, 2, first, 88, 0, pages,
                     len(data), 32, 2, 0, 14, 0)
    cd += struct.pack(">II", 0, 0)
    cd = cd.ljust(88, b"\0") + ident
    size = 20 + len(cd) + 32 * pages
    blob = struct.pack(">5I", 0xFADE0CC0, size, 1, 0, 20) + cd
    room = (size + 4095) & -4096
    struct.pack_into("<QQ", data, 40, len(data), room)
    hashes = b"".join(hashlib.sha256(data[i:i + PAGE]).digest() for i in range(0, len(data), PAGE))
    return bytes(data) + (blob + hashes).ljust(room, b"\0")


def macho(rng, base, size, sections):
    """An image whose load commands name code and data sections in one text segment."""
    names = b"".join(struct.pack("<16s16sQQ8I", name, b"__TEXT", base + at, n, at, 2, 0, 0, flags, 0, 0, 0)
                     for name, at, n, flags in sections)
    lc = struct.pack("<II16sQQQQ4I", 0x19, 72 + len(names), b"__TEXT", base, size, 0, size, 5, 5,
                     len(sections), 0) + names
    head = struct.pack("<8I", 0xFEEDFACF, 0x0100000C, 2, 6, 1, len(lc), 0, 0) + lc
    body = bytearray(code(rng, size))
    body[:len(head)] = head
    return bytes(body)


def header(maps, images=()):
    """maps: (address, size, file offset, protection, stub flag)."""
    h = bytearray(PAGE)
    h[:16] = b"dyld_v1  arm64e\0"
    at, slide = 0x200, 0x400
    struct.pack_into("<IIII", h, 16, at, len(maps), 0, 0)
    struct.pack_into("<II", h, 0x138, slide, len(maps))
    struct.pack_into("<QQ", h, 0x88, 0x800, len(images))
    for i, (address, size, off, prot, stubs) in enumerate(maps):
        struct.pack_into("<QQQII", h, at + 32 * i, address, size, off, prot, prot)
        struct.pack_into("<QQQQQQII", h, slide + 56 * i, address, size, off, 0, 0, 8 if stubs else 0, prot, prot)
    path = 0xC00
    for i, (name, address) in enumerate(images):
        struct.pack_into("<16xQII", h, 0x800 + 32 * i, address, 0, path)
        h[path:path + len(name)] = name.encode()
        path += len(name) + 1
    return bytes(h)


def cache(rng):
    """A main file with no code, one with three images, stub islands, and plain data."""
    base, second, third, data = 0x180000000, 0x181000000, 0x182000000, 0x183000000
    pure = 0x80000400
    a = macho(rng, second + PAGE, 5 * PAGE, ((b"__text", 1024, 3 * PAGE + 20, pure),
                                             (b"__const", 3 * PAGE + 2048, 4096, 0),
                                             (b"__auth_stubs", 4 * PAGE + 64, 256, pure)))
    b = macho(rng, second + 6 * PAGE, 9 * PAGE, ((b"__text", 4096, 9 * PAGE - 4096, pure),))
    crypto = macho(rng, second + 15 * PAGE, 2 * PAGE, ((b"__text", 2048, 2 * PAGE - 2048, pure),))
    c = macho(rng, second + 17 * PAGE, 3 * PAGE, ((b"text_env", 1024, 2 * PAGE, 0),))
    images = [("/usr/lib/a.dylib", second + PAGE), ("/usr/lib/b.dylib", second + 6 * PAGE),
              (CRYPTO, second + 15 * PAGE), ("/usr/lib/c.dylib", second + 17 * PAGE)]
    text = a + b + crypto + c
    stubs = code(rng, 5 * PAGE)
    values = code(rng, 7 * PAGE)
    return {
        MAIN: signed(header([(base, PAGE, 0, 5, False)], images)),
        MAIN + ".01": signed(header([(second, PAGE + len(text), 0, 5, False)]) + text),
        MAIN + ".02": signed(header([(third, PAGE, 0, 1, False),
                                     (third + PAGE, len(stubs), PAGE, 5, True)]) + stubs),
        MAIN + ".03.dylddata": signed(header([(data, PAGE, 0, 1, False),
                                              (data + PAGE, len(values), PAGE, 3, False)]) + values),
        MAIN + ".symbols": b"dyld_v1  arm64e\0" + bytes(100),
    }


def index(disk, path):
    rows = [hashlib.sha256(disk[i:i + 65536]).hexdigest() for i in range(0, len(disk), 65536)]
    path.write_text("static const unsigned char coral_hashes[][32]={\n" + "".join(
        '"' + "".join("\\x" + h[i:i + 2] for i in range(0, 64, 2)) + '",\n' for h in rows) + "};\n")


class RulesTest(unittest.TestCase):
    def test_table_and_groups(self):
        with tempfile.TemporaryDirectory() as td:
            exe = Path(td) / "rewrite"
            run(*FLAGS, *SAFE, "tests/rewrite.c", "-o", exe)
            run(exe)

    def test_every_word(self):
        with tempfile.TemporaryDirectory() as td:
            exe = Path(td) / "words"
            run(*FLAGS, "-O2", "tests/rewrite.c", "-o", exe, *([] if sys.platform == "darwin" else ["-pthread"]))
            run(exe, "words", stdout=subprocess.DEVNULL)

    def test_first_stage_values(self):
        receipt = {"size": 5, "original_crc": 7, "rewritten_crc": 9, "probe": {
            "file": MAIN + ".05", "offset": 16388, "original": 0xD65F0FFF, "rewritten": 0xD65F03C0}}
        text = ios_checks.rewrite_checks(receipt, 5, 7)
        self.assertEqual(text[0], 9)
        self.assertIn('"/System/Cryptexes/OS/System/Library/Caches/com.apple.dyld/' + MAIN + '.05"', text[1])
        self.assertIn("CORAL_PROBE_NOW 0xd65f03c0u", text[1])
        for key, value in (("size", 4), ("original_crc", 8), ("probe", {**receipt["probe"], "rewritten": 0xD65F0FFF}),
                           ("probe", {**receipt["probe"], "file": "../x"}),
                           ("probe", {**receipt["probe"], "offset": 3})):
            with self.assertRaises(ValueError):
                ios_checks.rewrite_checks({**receipt, key: value}, 5, 7)


@unittest.skipUnless((COMMON / "arch/arm64/tools/pacstrip.c").is_file() or "HAKIOS" in os.environ,
                     "needs the pinned HakiOS checkout")
class CacheTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        temp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(temp.cleanup)
        cls.dir = Path(temp.name)
        cls.rng = random.Random(855)
        cls.files = cache(cls.rng)
        cls.mount = cls.dir / "mounted"
        cls.source = cls.mount / cache_rewrite.CACHE
        cls.source.mkdir(parents=True)
        for name, data in cls.files.items():
            (cls.source / name).write_bytes(data)
        (cls.source / "other").write_bytes(code(cls.rng, 40960))
        ssl = cache_rewrite.flags()
        cls.pacstrip = cls.dir / "pacstrip"
        run("clang", "-O2", "-D_DEFAULT_SOURCE", *ssl, COMMON / "arch/arm64/tools/pacstrip.c", "-lcrypto",
            "-o", cls.pacstrip)
        cls.derived = cls.dir / "derived"
        cls.derived.mkdir()
        names = [cls.source / n for n in sorted(cls.files) if not n.endswith(".symbols")]
        run(cls.pacstrip, "cache", cls.derived, *names, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        cls.ssl = ssl

    def test_reference_copy(self):
        source = (COMMON / "arch/arm64/tools/pacstrip.c").read_text()
        copy = (ROOT / "tests/pacstrip_words.inc").read_text().split("// ---- copy ----\n")[1]
        self.assertGreater(len(copy), 5000)
        self.assertIn(copy, source)

    @unittest.skipUnless(sys.platform == "darwin", "needs transparent compression")
    def test_compressed_files(self):
        """24B156 stores its shared link-edit file compressed. Only that shape may pass."""
        with tempfile.TemporaryDirectory(dir=self.dir) as td:
            data, text = Path(td) / (MAIN + ".03.dylddata"), Path(td) / (MAIN + ".01")
            names = []
            for path, body in ((data, self.files[data.name]), (text, self.files[text.name])):
                # Code-free, and large enough to be worth compressing.
                plain = Path(td) / "plain"
                plain.write_bytes(body + bytes(1 << 20))
                run("ditto", "--hfsCompression", plain, path)
                self.assertTrue(path.stat().st_flags & 0x20)
                names.append(path)
            out = Path(td) / "derived"
            out.mkdir()
            for path in names:
                (out / path.name).write_bytes(path.read_bytes())
            self.assertEqual(cache_rewrite.unchanged([self.source / MAIN, data], out), [data.name])
            # The real file maps its one header page r-x. A second page is code.
            for size, wanted in ((PAGE, False), (2 * PAGE, True)):
                probe = Path(td) / "header"
                probe.write_bytes(header([(0x180000000, size, 0, 5, False)]))
                self.assertEqual(cache_rewrite.executable(probe), wanted)
            with self.assertRaisesRegex(ValueError, "would have to change"):
                cache_rewrite.unchanged([text], out)  # it maps code
            body = bytearray(data.read_bytes())
            body[-1] ^= 1
            (out / data.name).write_bytes(body)
            with self.assertRaisesRegex(ValueError, "would have to change"):
                cache_rewrite.unchanged([data], out)

    def view(self, disk, header):
        """The complete disk after the kernel function, built with sanitizers."""
        with tempfile.TemporaryDirectory(dir=self.dir) as td:
            (Path(td) / "table.h").write_bytes(header.read_bytes())
            run(*FLAGS, *SAFE, f"-I{td}", "tests/rewrite_apply.c", "-o", Path(td) / "apply")
            return subprocess.run([Path(td) / "apply"], input=disk, check=True, stdout=subprocess.PIPE).stdout

    def check_view(self, disk, out, extents, keep):
        """Compare with pacstrip byte for byte. All other bytes stay as installed."""
        rest = bytearray(out)
        for name, pieces in extents.items():
            got = b"".join(out[at:at + n] for at, n in pieces)[:len(self.files[name])]
            want = self.files[name] if name.endswith(".symbols") else (self.derived / name).read_bytes()
            if name == MAIN + ".01" and keep:
                # The kept image is the original, with the original hashes.
                old = self.files[name]
                limit, = struct.unpack_from("<Q", old, 40)
                slots = limit + 20 + struct.unpack_from(">I", old, limit + 36)[0]
                want = bytearray(want)
                want[15 * PAGE:17 * PAGE] = old[15 * PAGE:17 * PAGE]
                want[slots + 15 * 32:slots + 17 * 32] = old[slots + 15 * 32:slots + 17 * 32]
                want = bytes(want)
                self.assertNotEqual(want, (self.derived / name).read_bytes())
            self.assertTrue(got == want, name)
            for at, n in pieces:
                rest[at:at + n] = disk[at:at + n]
        self.assertTrue(rest == disk, "bytes outside the cache changed")

    def test_real_apfs(self):
        """mkapfs and the kernel's APFS reader, with the cache in the second container."""
        for keep in ((), (CRYPTO,)):
            work = Path(tempfile.mkdtemp(dir=self.dir))
            images = []
            for name, tree in (("System", self.mount / "System/Library/Caches"), ("OS", self.mount),
                               ("App", self.mount / "System/Library/Caches")):
                for slack in range(256, 272):
                    image = work / f"{name}.apfs"
                    run(sys.executable, COMMON / "tools/apfs/mkapfs.py", "--slack", slack, "-o", image,
                        f"{name}={tree}", stdout=subprocess.DEVNULL)
                    if image.stat().st_size % 65536 == 0:
                        break
                images.append(image.read_bytes())
            disk = b"".join(images)
            (work / "test").mkdir()
            (work / "test/system.apfs").write_bytes(disk)
            (work / "mounted").mkdir()
            (work / "mounted/os").symlink_to(self.mount)
            index(disk, work / "coral_index.h")
            pages = tuple(len(i) // 4096 for i in images)
            args = work, COMMON, work / "coral_index.h", work / "table.h", work / "receipt.json"
            restore = cache_rewrite.KNOWN["24B156"][2]
            for archive, size in (("0" * 64, pages), (restore, cache_rewrite.PAGES)):
                (work / "inputs.json").write_text(json.dumps({"archive": archive}))
                with mock.patch.object(cache_rewrite, "PAGES", size), self.assertRaises(ValueError):
                    cache_rewrite.generate(*args)
            with mock.patch.multiple(cache_rewrite, PAGES=pages, KEEP=keep):
                cache_rewrite.generate(*args)
            self.assertEqual(sorted(p.name for p in (work / "test").iterdir()), ["system.apfs"])
            out = self.view(disk, work / "table.h")
            extents = {}
            for name, data in self.files.items():
                at = disk.index(data, len(images[0]))
                self.assertLess(at, len(images[0]) + len(images[1]))
                extents[name] = [(at, (len(data) + 4095) & -4096)]
            self.check_view(disk, out, extents, keep)
            receipt = json.loads((work / "receipt.json").read_text())
            probe = receipt["probe"]
            data, new = self.files[probe["file"]], (self.derived / probe["file"]).read_bytes()
            self.assertEqual((data[probe["offset"]:][:4], new[probe["offset"]:][:4]),
                             (struct.pack("<I", probe["original"]), struct.pack("<I", probe["rewritten"])))
            self.assertEqual(bool(receipt["kept"]), bool(keep))
            # The identical copies in the other containers are not the installed cache.
            self.assertEqual(out[:len(images[0])], images[0])

    def fragments(self, flags=0, hole=False):
        """Files in shuffled pieces of 1 to 3 pages, surrounded by other code."""
        rng = random.Random(4)
        pieces = []
        for name, data in self.files.items():
            pages, at = (len(data) + 4095) // 4096, 0
            while at < pages:
                n = min(rng.randrange(1, 4), pages - at)
                pieces.append((name, at, n))
                at += n
        rng.shuffle(pieces)
        # Page zero of a container is its header, never file data.
        disk, extents, lines = bytearray(code(rng, 65536 + 4096)), {n: [] for n in self.files}, []
        for name, at, n in pieces:
            disk += code(rng, 4096 * rng.randrange(3))
            extents[name].append((at, len(disk), n * 4096))
            lines.append(f"{name} {len(self.files[name])} {flags} {at * 4096} {n * 4096} "
                         f"{(0 if hole and at else len(disk) - 65536) // 4096}")
            disk += self.files[name][at * 4096:(at + n) * 4096].ljust(n * 4096, b"\0")
        disk += code(rng, 65536 + (-len(disk) % 65536))
        return bytes(disk), {n: [(a, b) for _, a, b in sorted(e)] for n, e in extents.items()}, lines

    def table(self, disk, lines, *, derived=None, keep=(CRYPTO,), digests=None, first=16):
        """Build the tool with the test extents and run it. Return its header or the error text."""
        work = Path(tempfile.mkdtemp(dir=self.dir))
        (work / "disk").write_bytes(disk)
        (work / "extents").write_text("\n".join(lines) + "\n")
        index(digests or disk, work / "coral_index.h")
        run(*FLAGS, *SAFE, "-D_DEFAULT_SOURCE", *self.ssl, "-Itests/extents", f"-I{work}",
            "tools/cache_rewrite.c", "-lz", "-lcrypto", "-o", work / "tool")
        pages = len(disk) // 4096 - first
        done = subprocess.run([work / "tool", work / "disk", str(first), str(pages), "/" + cache_rewrite.CACHE,
                               derived or self.derived, work / "table.h", work / "receipt.json", *keep],
                              env={**os.environ, "CORAL_TEST_EXTENTS": str(work / "extents")},
                              capture_output=True, text=True)
        self.assertNotIn("Sanitizer", done.stderr)
        if done.returncode:
            self.assertFalse((work / "table.h").exists())
            return done.stderr
        return work / "table.h"

    def test_fragments(self):
        disk, extents, lines = self.fragments()
        for keep in ((), (CRYPTO,)):
            header = self.table(disk, lines, keep=keep)
            self.assertIsInstance(header, Path, header)
            self.check_view(disk, self.view(disk, header), extents, keep)
            patches = re.findall(r"^\{\d+u,(\d+),\d+\},$", header.read_text(), re.M)
            self.assertTrue(any(int(n) % 32 for n in patches), "no hash was split between extents")

    def test_refusals(self):
        disk, extents, lines = self.fragments()
        cases = [
            ("not a plain uncompressed file", dict(lines=self.fragments(flags=1)[2])),
            ("not a plain uncompressed file", dict(lines=self.fragments(flags=2)[2])),
            ("not a plain uncompressed file", dict(lines=self.fragments(flags=4)[2])),
            ("unexpected extent", dict(lines=self.fragments(hole=True)[2])),
            ("differs from the index", dict(digests=code(self.rng, len(disk)))),
            ("does not have the size", dict(digests=disk[:-65536])),
            ("is not in the cache", dict(keep=("/usr/lib/missing.dylib",))),
        ]
        # A disk that is not the source of the mount fails before any table.
        at, _ = extents[MAIN + ".01"][3]
        broken = bytearray(disk)
        broken[at] ^= 1
        cases.append(("fails its own signature", dict(disk=bytes(broken))))
        name = MAIN + ".01"
        good = (self.derived / name).read_bytes()
        old = self.files[name]
        changed = next(i for i in range(2 * PAGE, len(old), 4) if good[i:i + 4] != old[i:i + 4])
        plain = next(i for i in range(2 * PAGE, len(old), 4) if old[i:i + 4] == b"\xc0\x03\x5f\xd6")
        limit, = struct.unpack_from("<Q", old, 40)
        slots = limit + 20 + struct.unpack_from(">I", old, limit + 36)[0]
        for why, offset, value in (
                ("not a known rewrite", changed, b"\x01\x02\x03\x04"), ("not a known rewrite", plain, b"\x1f\x20\x03\xd5"),
                ("pacstrip hash", slots + 7, b"\xaa"), ("signature changed", limit + 8, b"\1"),
                ("signature changed", len(old) - 1, b"\1"),
                # A skipped rewrite is legal data, but its page hash then differs.
                ("pacstrip hash", changed, old[changed:changed + 4])):
            cases.append((why, dict(derived={name: good[:offset] + value + good[offset + len(value):]})))
        data = (self.derived / (MAIN + ".03.dylddata")).read_bytes()
        cases.append(("changed data", dict(derived={MAIN + ".03.dylddata": data[:PAGE] + b"\1" + data[PAGE + 1:]})))
        cases.append(("missing or has another size", dict(derived={name: good + b"\0"})))
        cases.append(("nothing to rewrite", dict(derived=self.files)))
        for why, change in cases:
            with self.subTest(why=why, change=list(change)):
                args = {"disk": disk, "lines": lines, **change}
                if isinstance(args.get("derived"), dict):
                    folder = Path(tempfile.mkdtemp(dir=self.dir))
                    for n in self.files:
                        if not n.endswith(".symbols"):
                            (folder / n).write_bytes(args["derived"].get(n) or (self.derived / n).read_bytes())
                    args["derived"] = folder
                self.assertIn(why, str(self.table(args.pop("disk"), args.pop("lines"), **args)))

    def test_signature_layout(self):
        """More than one page order is possible in a CodeDirectory. Accept only the plain one."""
        name = MAIN + ".02"
        old = self.files[name]
        limit, = struct.unpack_from("<Q", old, 40)
        for offset, value in ((36 + 20, b"\1"), (37 + 20, b"\4"), (39 + 20, b"\x20"), (44 + 20, b"\1"), (35 + 20, b"\1")):
            at = limit + offset
            bad = old[:at] + value + old[at + 1:]
            files = {**self.files, name: bad}
            with self.subTest(offset=offset), mock.patch.object(type(self), "files", files):
                disk, _, lines = self.fragments()
                self.assertIn("unsupported CodeDirectory", str(self.table(disk, lines)))


if __name__ == "__main__":
    unittest.main()
