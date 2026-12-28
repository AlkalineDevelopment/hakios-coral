#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Private Pixel startup material. Never edit the mounted restore."""
import argparse
import datetime
import hashlib
from pathlib import Path
import plistlib
import re

PROFILE = "97a06e1025ceabee2cacc3bd9481bb5fa2101d4dbd481c4044446df22f5c5581"
DOMAINS = Path(__file__).resolve().parents[1] / "drivers/coral_domains.h"
# The ten unavailable iPhone sources from run 81 plus optional Tarc.
# No synthetic events, stale values or watchdog substitutions for these.
UNAVAILABLE = frozenset("TG0V mic2 Prs0 TP1A TP2C TP3R TP4H TP5d TP0Z TN0n Tarc".split())


def domain_names():
    names = re.findall(r'X\("([A-Za-z0-9]{3})", "(Coral [A-Za-z0-9]+)",', DOMAINS.read_text())
    if len(names) != 7 or len(dict(names)) != 7:
        raise ValueError("Expected seven Pixel sensor groups")
    return dict(names)


def pixel_profile(raw):
    if hashlib.sha256(raw).hexdigest() != PROFILE:
        raise ValueError("Expected the original 24B156 thermal profile")
    board = plistlib.loads(raw)
    groups = domain_names()
    products, removed, assigned = set(), set(), set()
    sensors = []
    for src in board["Sensors"]:
        row = src.copy()
        key = row["4CharCode"]
        if key in UNAVAILABLE:
            removed.add(key)
            continue
        if not row.get("synthSensor"):
            if key[:3] in groups:
                if key[-1] not in ("a", "f", "x"):
                    raise ValueError("Unexpected temperature statistic")
                prefix = "Max: " if key[-1] == "x" else "Avg: "
                row["matchName"] = prefix + groups[key[:3]]
                assigned.add(key)
            if not row.get("requiresWatchDog", True):
                raise ValueError("Unsupervised physical input")
            products.add(row["matchName"])
        sensors.append(row)
    if (removed != UNAVAILABLE or len(assigned) != 21 or len(products) != 26
            or len(sensors) != 51 or sum(bool(x.get("synthSensor")) for x in sensors) != 12):
        raise ValueError("Unexpected Pixel sensor count")
    board["Sensors"] = sensors
    return plistlib.dumps(board, fmt=plistlib.FMT_BINARY, sort_keys=False)


def aliases(root):
    # The APFS aliases are added before the writable /var covers the
    # staging directory. They refer to directories on the same volume.
    src = root / "private/var/staged_system_apps"
    if not src.is_dir() or src.is_symlink():
        raise ValueError("Missing application staging directory")
    dest = root / "Applications"
    names = {item.name.casefold() for item in dest.iterdir()}
    result = []
    for app in sorted(src.glob("*.app")):
        name = app.name
        if (not re.fullmatch(r"[a-zA-Z0-9][a-zA-Z0-9_. -]{0,90}\.app", name)
                or name.casefold() in names or not app.is_dir() or app.is_symlink()):
            raise ValueError("Invalid or conflicting application directory")
        info = app / "Info.plist"
        if info.is_symlink() or not plistlib.loads(info.read_bytes()).get("CFBundleIdentifier"):
            raise ValueError("Bad staged bundle manifest")
        result.append(name)
        names.add(name.casefold())
    if len(result) != 50:
        raise ValueError("Expected 50 24B156 application bundles")
    return result


def setup_preferences():
    # A new, account-free data volume. Never export user preferences.
    return plistlib.dumps(dict(SetupDone=True, SetupFinishedAllSteps=True, SetupVersion=99,
                                ForceNoBuddy=True, SetupState="SetupUsingAssistant",
                                SetupLastExit=datetime.datetime.now(datetime.timezone.utc).replace(
                                    tzinfo=None, microsecond=0)), fmt=plistlib.FMT_BINARY)


def array(name, data):
    text = ["static const unsigned char " + name + "[]={"]
    text.extend(",".join(map(str, data[i:i+24])) + "," for i in range(0, len(data), 24))
    return "\n".join(text) + "\n};\n"


def generate(root, header, setup_done):
    folder = root / "System/Library/ThermalMonitor"
    config = folder / "N104AP-Info.plist"
    if config.is_symlink() or list(folder.iterdir()) != [config]:
        raise ValueError("Unexpected thermal bundle")
    profile = pixel_profile(config.read_bytes())
    apps = aliases(root)
    with header.open("x") as f:
        f.write(array("pixel_thermal", profile))
        if setup_done:
            f.write(array("pixel_setup", setup_preferences()))
        # No pointers or linker fixups in the freestanding first process.
        f.write("static const char pixel_apps[][96]={\n")
        for name in apps:
            f.write(f'    "{name}",\n')
        f.write("};\n")
    print(f"Pixel thermal profile, 26 measured products, {len(apps)} app aliases, setup_done={setup_done}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("header", type=Path)
    parser.add_argument("--setup-done", action="store_true")
    args = parser.parse_args()
    generate(args.root, args.header, args.setup_done)
