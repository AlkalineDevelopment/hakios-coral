"""Exercise the fresh-volume metadata reader with synthetic, host-independent data."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from var_template import ROOT, inventory, render, with_service_directories


def inode(name, kind=4, mode="040755", size=0, uid=501):
    return f"/private/var/{name}\t{kind}\t{mode}\t{uid}\t501\t{size}\t0000000000000000"


class FreshVolume(unittest.TestCase):
    def test_service_directories(self):
        entries = inventory([inode(p) for p in ("db", "db/diagnostics", "root", "root/Library",
                                                "mobile", "mobile/Library")])
        result = with_service_directories(entries)
        self.assertEqual(len(entries), 6)
        self.assertEqual(len(result), 17)
        self.assertEqual(with_service_directories(result), result)
        self.assertEqual(result[ROOT / "db/diagnostics"], entries[ROOT / "db/diagnostics"])
        for name in ("db/diagnostics/timesync", "db/uuidtext"):
            self.assertEqual(result[ROOT / name], (4, 0o755, 272, 272, 0))
        self.assertEqual(result[ROOT / "containers/Bundle"], (4, 0o755, 0, 0, 0))
        self.assertEqual(result[ROOT / "mobile/Containers/Data"], (4, 0o755, 501, 501, 0))
        self.assertEqual(result[ROOT / "root/Library/Logs"], (4, 0o700, 0, 0, 0))
        output = render(result, lambda _: self.fail("Only empty directories expected"))
        self.assertLess(output.index('"/private/var/containers"'), output.index("containers/Data"))
        self.assertLess(output.index('"/private/var/db/diagnostics"'), output.index("diagnostics/timesync"))
        # Never widen an existing directory, traverse a link, or overwrite a file.
        entries[ROOT / "containers"] = (4, 0o700, 99, 99, 0)
        self.assertEqual(with_service_directories(entries)[ROOT / "containers"], (4, 0o700, 99, 99, 0))
        for path, kind in (("db/uuidtext", 8), ("db/diagnostics", 10), ("mobile/Containers", 8)):
            with self.assertRaises(ValueError):
                with_service_directories({**entries, ROOT / path: (kind, 0o755, 0, 0, 0)})
        with self.assertRaises(ValueError):
            with_service_directories({})

    def test_owners_modes_order_and_data(self):
        entries = inventory([inode("mobile/info", 8, "100444", 3), inode("mobile", mode="040711"),
                             inode("MobileAsset"), inode("MobileAsset/cache"),
                             inode("staged_system_apps"), inode("tmp", mode="041777", uid=0)])
        out = render(entries, lambda path: b"abc")
        self.assertIn('"/private/var/mobile", 0711, 501, 501, 0,', out)
        self.assertIn('"/private/var/tmp", 01777, 0, 501, 0,', out)
        self.assertIn('"/private/var/mobile/info", 0444, 501, 501, 1, 0, 3', out)
        self.assertLess(out.index('"/private/var/mobile"'), out.index("mobile/info"))
        self.assertIn("97,98,99,", out)
        self.assertNotIn("cache", out)
        self.assertNotIn("staged_system_apps", out)
        with self.assertRaises(ValueError):
            render(entries, lambda path: b"ab")

    def test_invalid_metadata(self):
        for rows in (
            [inode("..")], [inode("x/../y")], [inode('bad"name')], [inode("x/y")],
            [inode("x"), inode("x")], [inode("x", 10, "120755")],
            [inode("x", 8, "100755")], [inode("x", 8, "100644", 65537)],
            [inode("x", 8, "040755")], [inode("x", uid=-1)],
            [inode("x", 8, "100644"), inode("x/y")],
            [inode("x").replace("/private/var/", "/private/var2/")],
        ):
            with self.subTest(rows=rows), self.assertRaises(ValueError):
                inventory(rows)


if __name__ == "__main__":
    unittest.main()
