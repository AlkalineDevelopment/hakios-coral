"""Exercise the fresh-volume metadata reader with synthetic, host-independent data."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from var_template import inventory, render


def inode(name, kind=4, mode="040755", size=0, uid=501):
    return f"/private/var/{name}\t{kind}\t{mode}\t{uid}\t501\t{size}\t0000000000000000"


class FreshVolume(unittest.TestCase):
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
