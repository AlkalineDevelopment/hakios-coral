#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Private Pixel startup material. Never edit the mounted restore."""
import argparse
import datetime
import hashlib
from pathlib import Path
import plistlib
import re

import metal_bundle

PROFILE = "97a06e1025ceabee2cacc3bd9481bb5fa2101d4dbd481c4044446df22f5c5581"
DOMAINS = Path(__file__).resolve().parents[1] / "drivers/coral_domains.h"
# The ten unavailable iPhone sources from run 81 plus optional Tarc.
# No synthetic events, stale values or watchdog substitutions for these.
UNAVAILABLE = frozenset("TG0V mic2 Prs0 TP1A TP2C TP3R TP4H TP5d TP0Z TN0n Tarc".split())
POWERLOG = "com.apple.PerfPowerServices"
WATCHDOG = "com.apple.watchdogd"
POWERLOG_PATH = "/private/var/db/com.apple.xpc.launchd/disabled.plist"
POWERLOG_ENDPOINTS = frozenset(("com.apple.powerlog-GRRRR-Lite", "com.apple.powerlog.plxpclogger.xpc",
                                "com.apple.powerlog_mover"))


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
    products, absent, assigned = set(), set(), set()
    sensors = []
    for src in board["Sensors"]:
        row = src.copy()
        key = row["4CharCode"]
        if key in UNAVAILABLE:
            # Keep the full product's four-character lookup table, including
            # indices used by virtual sensors. No provider or substitute
            # value for unconnected hardware. Tarc is already optional.
            absent.add(key)
            row["requiresWatchDog"] = False
            sensors.append(row)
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
    if (absent != UNAVAILABLE or len(assigned) != 21 or len(products) != 26
            or len(sensors) != 62 or sum(bool(x.get("synthSensor")) for x in sensors) != 12):
        raise ValueError("Unexpected Pixel sensor count")
    if [x["4CharCode"] for x in sensors] != [x["4CharCode"] for x in board["Sensors"]]:
        raise ValueError("Changed thermal sensor indices")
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


def powerlog_preferences(root, watchdog_trial=False):
    """Check the stock job definitions. The optional second job is RAM-only."""
    target = root / POWERLOG_PATH.lstrip("/")
    if (not target.parent.is_dir() or target.parent.is_symlink() or
            target.exists() or target.is_symlink()):
        raise ValueError("Expected an empty launchd override location")
    library = root / "System/Library"
    jobs = plistlib.loads((library / "xpc/launchd.plist").read_bytes())["LaunchDaemons"]
    path = f"/System/Library/LaunchDaemons/{POWERLOG}.plist"
    job = jobs.get(path, {})
    policy = plistlib.loads((library / "LaunchDaemons/com.apple.jetsamproperties.N104.plist").read_bytes())
    entry = policy["Version4"]["Daemon"]["Override"][POWERLOG]
    owners = {k for k, v in jobs.items() if v.get("Label") == POWERLOG or
              POWERLOG_ENDPOINTS.intersection(v.get("MachServices", {}))}
    if (owners != {path} or job.get("Label") != POWERLOG or
            job.get("ProgramArguments") != ["/usr/libexec/PerfPowerServices"] or
            job.get("KeepAlive") is not True or job.get("Disabled", False) is not False or
            job.get("DisableAllowed", True) is not True or entry.get("DisableAllowed", True) is not True or
            set(job.get("MachServices", {})) != POWERLOG_ENDPOINTS or
            any(v is not True for v in job["MachServices"].values())):
        raise ValueError("Unexpected PowerLog job or policy")
    disabled = {POWERLOG: True}
    if watchdog_trial:
        wd = jobs[f"/System/Library/LaunchDaemons/{WATCHDOG}.plist"]
        rules = policy["Version4"]["Daemon"]["Override"][WATCHDOG]
        trigger = wd["LaunchEvents"]["com.apple.iokit.matching"]["com.apple.driver.watchdog"]
        if (wd.get("Label") != WATCHDOG or wd.get("ProgramArguments") != ["/usr/libexec/watchdogd"]
                or trigger.get("IOProviderClass") != "IOWatchdog"
                or wd.get("DisableAllowed", True) is not True or rules.get("DisableAllowed", True) is not True
                or sum(j.get("Label") == WATCHDOG for j in jobs.values()) != 1):
            raise ValueError("Unexpected watchdog job or policy")
        disabled[WATCHDOG] = True
    return plistlib.dumps(disabled, fmt=plistlib.FMT_BINARY)


def check_powerlog(root, stage, image, enabled, watchdog_trial=False):
    marker = b"CORAL WD OVERLAY PASS" if watchdog_trial else b"CORAL POWERLOG PREFERENCES PASS"
    if (watchdog_trial and not enabled) or stage.count(WATCHDOG.encode()) != int(watchdog_trial):
        raise ValueError("Unexpected watchdog preference")
    target = POWERLOG_PATH.encode()
    if any(stage.count(k) != int(enabled) for k in (target + b"\0", b"disabled.plist", marker,
                                                    POWERLOG.encode())):
        raise ValueError("Unexpected PowerLog preference markers")
    if enabled:
        parent = target.rsplit(b"/", 1)[0]
        if (stage.count(parent + b"\0") != 1 + int(watchdog_trial) or
                stage.count(powerlog_preferences(root, watchdog_trial)) != 1 or
                b"exec_log=PerfPowerServices exec_deny=PerfPowerServices,driverkitd " not in image):
            raise ValueError("PowerLog override or execution trace mismatch")


def generate(root, header, setup_done, powerlog_off=False, watchdog_trial=False):
    folder = root / "System/Library/ThermalMonitor"
    config = folder / "N104AP-Info.plist"
    if config.is_symlink() or list(folder.iterdir()) != [config]:
        raise ValueError("Unexpected thermal bundle")
    profile = pixel_profile(config.read_bytes())
    apps = aliases(root)
    if powerlog_off and not setup_done:
        raise ValueError("PowerLog comparison requires Setup preferences")
    if watchdog_trial and not powerlog_off:
        raise ValueError("Trial requires existing Pixel Data profile")
    override = powerlog_preferences(root, watchdog_trial) if powerlog_off else None
    with header.open("x") as f:
        f.write(array("pixel_thermal", profile))
        if setup_done and not watchdog_trial:
            f.write(array("pixel_setup", setup_preferences()))
        if override:
            f.write(array("pixel_powerlog", override))
        # No pointers or linker fixups in the freestanding first process.
        f.write("static const char pixel_apps[][96]={\n")
        for name in apps:
            f.write(f'    "{name}",\n')
        f.write("};\n")
    print(f"Pixel thermal profile, 26 measured products, {len(apps)} app aliases, setup_done={setup_done}")


def check_volume_version(stage, current, migration_seed=False):
    # No result in ordinary profiles. The explicit comparison must carry
    # precisely the two Mi 9 keys and both builds must match the restore.
    values = {"LastSystemVersion": "24B156"}
    if migration_seed:
        if not current:
            raise ValueError("Migration seed needs a current volume")
        values["DMLastMigrationResults"] = {"buildVersion": "24B156", "success": True}
    expected = plistlib.dumps(values, fmt=plistlib.FMT_BINARY)
    if (stage.count(expected) != int(current) or stage.count(b"LastSystemVersion") != int(current)
            or stage.count(b"CORAL STAGE fresh var version ready") != int(current)
            or stage.count(b"CORAL STAGE migration result seeded") != int(migration_seed)
            or stage.count(b"DMLastMigrationResults") != int(migration_seed)):
        raise ValueError("Unexpected fresh volume version or migration result")


def check_display(stage, kernel, library, extend_idle=False):
    """The optional display component has exactly one consumer in the stage."""
    name = b"/private/preboot/libcoral-display.dylib"
    profile = name + b" SpringBoard\0"
    log = b"kern.hakios.coral_display\0"
    markers = (profile, b"CORAL DISPLAY PROFILE PASS", b"kern.exec_inject\0", log)
    if library is None:
        if extend_idle or name in stage or any(m in stage for m in markers):
            raise ValueError("Unexpected display component")
        return
    if any(stage.count(m) != 1 for m in markers) or stage.count(name + b" ") != 1:
        raise ValueError("Expected a SpringBoard-only display profile")
    # Mach-O 64, arm64e, MH_DYLIB. Check the code retrieved from APFS,
    # independent of the compiler output and the signed job list.
    if not library.startswith(bytes.fromhex("cffaedfe 0c000001 02000080 06000000")):
        raise ValueError("Expected an arm64e display library")
    required = (name + b"\0", log, b"BLSHOSDisplayInterface\0",
                b"transitionToDisplayMode:withDuration:didChangeAlwaysOnBrightnessCurve:\0",
                b"didCompleteTransitionToDisplayMode:withError:\0")
    idle = (b"SBBacklightIdleTimer", b"_effectiveTimeoutForBaseTimeout:", b"five minutes later")
    if (stage.count(library) != 1 or any(m not in library for m in required)
            or any((token in library) != extend_idle for token in idle)
            or b"hw.backlight.power" in library
            or b"coral_display\0" not in kernel or b"CORAL DISPLAY PROFILE PASS" not in kernel):
        raise ValueError("Display library or observer mismatch")


def check_metal(stage, kernel, image, bundle, clients=""):
    """The Metal plug-in of the stage, who may use it, and nothing of it in other images."""
    lines = (b"CORAL METAL ON\n", b"CORAL METAL HELD BACK\n", b"CORAL METAL NOT NAMED\n",
             b"/System/Library/Extensions/HakiosMetal.bundle\0", b"/private/var/db/hakios-metal-cache/trial\0")
    if bundle is None:
        if (clients or b"HakiosMetal" in stage or b"CORAL METAL" in stage or b"metal_procs=" in image):
            raise ValueError("Unexpected Metal component")
        return
    files = metal_bundle.read_folder(bundle)
    metal_bundle.check(files)
    for name, (_, data) in files.items():
        # Two compiled shaders may be equal. The plug-in may not be there twice.
        if data is not None and not 1 <= stage.count(data) <= (len(files) if name.endswith(".stage") else 1):
            raise ValueError(f"The stage does not hold the checked {name}")
    # The plug-in names the trial file too. Look at the first process alone.
    first = stage.replace(files["HakiosMetal"][1], b"")
    if (any(first.count(line) != 1 for line in lines) or b"kern.hakios.coral_metal" not in first or
            len(stage) != 16 << 20 or b"coral_metal\0" not in kernel):
        raise ValueError("The first stage and the kernel do not agree about Metal")
    names = clients.split(",") if clients else []
    if (any(not re.fullmatch(r"[A-Za-z0-9_.-]{1,32}", name) for name in names) or
            re.findall(rb" metal_procs=([^ \0]*)", image.replace(stage, b"").replace(kernel, b"")) !=
            [clients.encode()]):
        raise ValueError("Unexpected list of Metal programs")


def audit(root, stage, kernel, image, setup_done, epoch, current=False, migration_seed=False,
          display_library=None, powerlog_off=False, watchdog_trial=False, metal=None, metal_clients=""):
    """Check the shipped bytes independently of generated C headers."""
    if not stage or not kernel or image.count(stage) != 1 or image.count(kernel) != 1:
        raise ValueError("Image does not contain the exact stage and kernel")
    check_volume_version(stage, current, migration_seed)
    if display_library is not None and (not setup_done or current or migration_seed):
        raise ValueError("Display profile requires fresh data with Setup preferences")
    check_display(stage, kernel, display_library, watchdog_trial)
    if powerlog_off and display_library is None:
        raise ValueError("PowerLog comparison requires the display trace")
    check_powerlog(root, stage, image, powerlog_off, watchdog_trial)
    check_metal(stage, kernel, image, metal, metal_clients)
    if ((b"CORAL TRIAL NO IOWATCHDOG" in kernel) != watchdog_trial or
            (b"CORAL WD OVERLAY PASS" in stage) != watchdog_trial or
            (b"CORAL WD OVERLAY PASS" in kernel) != watchdog_trial or
            (watchdog_trial and (b"CORAL WATCHDOG registration failed" in kernel or
                                 b"CORAL POWERLOG PREFERENCES PASS" in stage))):
        raise ValueError("Watchdog kernel and first stage disagree")
    for marker in (b"CORAL HOST UUID PASS", b"CORAL HOST UUID UNAVAILABLE"):
        if stage.count(marker) != 1:
            raise ValueError("Missing Pixel host UUID probe")
    if (stage.count(b"/ByHost/com.apple.migration.") != int(current)
            or b"com.apple.migration..plist" in stage):
        raise ValueError("Incorrect host preference path")
    profile = pixel_profile((root / "System/Library/ThermalMonitor/N104AP-Info.plist").read_bytes())
    if stage.count(profile) != 1:
        raise ValueError("Wrong Pixel thermal profile in stage")
    for row in plistlib.loads(profile)["Sensors"]:
        if row.get("synthSensor") or row["4CharCode"] in UNAVAILABLE:
            continue
        if row["matchName"].encode() + b"\x00" not in kernel:
            raise ValueError("Temperature product missing from kernel")
    apps = b"".join(name.encode().ljust(96, b"\x00") for name in aliases(root))
    if stage.count(apps) != 1:
        raise ValueError("Wrong staged application aliases")
    for marker in (b"CORAL SETUP PREFERENCES PASS", b"com.apple.purplebuddy.plist", b"SetupDone"):
        if stage.count(marker) != int(setup_done and not watchdog_trial):
            raise ValueError("Wrong Setup option in stage")
    if setup_done and not watchdog_trial:
        pos = stage.rfind(b"bplist00", 0, stage.index(b"SetupDone"))
        expected = setup_preferences()
        prefs = plistlib.loads(stage[pos:pos+len(expected)])
        reference = plistlib.loads(expected)
        reference.pop("SetupLastExit")
        last = prefs.pop("SetupLastExit", None)
        if not isinstance(last, datetime.datetime) or prefs != reference:
            raise ValueError("Unexpected Setup preferences")
        if last.replace(tzinfo=datetime.timezone.utc).timestamp() > epoch:
            raise ValueError("Setup date exceeds boot calendar")
    print(f"Verified Pixel stage, kernel, 26 products, 50 apps, setup_done={setup_done}, "
          f"current_var={current}, migration_seed={migration_seed}, display={display_library is not None}, "
          f"powerlog_off={powerlog_off}, watchdog_trial={watchdog_trial}, "
          f"metal={metal_clients or 'backboardd only' if metal else None}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("output_or_stage", type=Path)
    parser.add_argument("--setup-done", action="store_true")
    parser.add_argument("--powerlog-off", action="store_true", help="compare a RAM-only PowerLog override")
    parser.add_argument("--watchdog-trial", action="store_true", help="temporary launchd and driver comparison")
    parser.add_argument("--current-var", action="store_true", help="require the fresh build marker during audit")
    parser.add_argument("--migration-seed", action="store_true", help="require a synthetic Mi 9 result during audit")
    parser.add_argument("--display-library", type=Path, help="audit the signed component read from the stage")
    parser.add_argument("--metal", type=Path, help="audit the plug-in bundle read from the stage")
    parser.add_argument("--metal-clients", default="", help="expected programs besides backboardd")
    parser.add_argument("--audit", type=Path, nargs=2, metavar=("KERNEL", "IMAGE"))
    args = parser.parse_args()
    if args.audit:
        audit(args.root, args.output_or_stage.read_bytes(), args.audit[0].read_bytes(),
              args.audit[1].read_bytes(), args.setup_done, int(args.output_or_stage.stat().st_mtime),
              args.current_var, args.migration_seed,
              args.display_library.read_bytes() if args.display_library else None, args.powerlog_off,
              args.watchdog_trial, args.metal, args.metal_clients)
    else:
        if args.current_var or args.migration_seed or args.display_library or args.metal:
            parser.error("volume checks require --audit")
        generate(args.root, args.output_or_stage, args.setup_done, args.powerlog_off, args.watchdog_trial)
