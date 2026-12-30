#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Private Pixel startup material. Never edit the mounted restore."""
import argparse
import datetime
import hashlib
from pathlib import Path
import json
import plistlib
import re

import inject
import metal_bundle

PROFILE = "97a06e1025ceabee2cacc3bd9481bb5fa2101d4dbd481c4044446df22f5c5581"
DOMAINS = Path(__file__).resolve().parents[1] / "drivers/coral_domains.h"
# The ten unavailable iPhone sources from run 81 plus optional Tarc.
# No synthetic events, stale values or watchdog substitutions for these.
UNAVAILABLE = frozenset("TG0V mic2 Prs0 TP1A TP2C TP3R TP4H TP5d TP0Z TN0n Tarc".split())
POWERLOG = "com.apple.PerfPowerServices"
WATCHDOG = "com.apple.watchdogd"
# Services that iOS starts in vain, with their program and one of their names.
# fairplayd leaves about every ten seconds and is started again. Why was not
# looked into, since Apple's sign-in is out of scope for now. bluetoothd was here
# until this port had a Bluetooth driver: it quit at once, and SpringBoard waited
# for it (runs 117, 120 and 132). It needs its controller before it starts.
# frauddefensed fetches Apple's signatures of fraudulent calls and messages and
# writes them into a database one by one, with a core to itself for minutes after
# a start on the charger (run 248). There are no calls and no Messages here.
ABSENT = {"com.apple.fairplayd.H2": ("/usr/sbin/fairplayd.H2", "com.apple.fairplayd"),
          "com.apple.frauddefensed": ("/usr/libexec/frauddefensed", "com.apple.frauddefensed")}
POWERLOG_PATH = "/private/var/db/com.apple.xpc.launchd/disabled.plist"
POWERLOG_ENDPOINTS = frozenset(("com.apple.powerlog-GRRRR-Lite", "com.apple.powerlog.plxpclogger.xpc",
                                "com.apple.powerlog_mover"))
WALLPAPER = "/Library/Wallpaper/DefaultWallpapers~iphone.plist"
# Stripe Yellow, six CoreAnimation shapes for any screen class. The same
# choice as Cepheus mkimage26.py default_wallpaper, see NOTICE.md.
STRIPE = {"wallpaperIdentifier": 7370, "collectionIdentifier": "2939274C-F444-4AA8-806E-6E3FAFBA79B1"}
# Selectors and names each library has to contain. An entry in inject.list
# without a row here cannot pass the audit.
DICTATION = (b"AFDictationConnection", b"_tellSpeechDelegateAvailabilityChanged")
CONTENTS = {
    "libcoral-display.dylib": (b"BLSHOSDisplayInterface",
                               b"transitionToDisplayMode:withDuration:didChangeAlwaysOnBrightnessCurve:",
                               b"didCompleteTransitionToDisplayMode:withError:", b"hw.backlight.power",
                               b"NSStringFromBLSBacklightDisplayMode", b"BrightnessSystemClient", b"hw.backlight.level"),
    "libcoral-edr.dylib": (b"backboardd", b"/System/Library/PrivateFrameworks/libEDR.framework/libEDR",
                           b"EDRServerStartService", b"EDRServerAddMainDisplay", b"BrightnessSystemClient", b"hw.backlight.level",
                           b"kern.hakios.motion_ring", b"kern.hakios.sensors_wanted"),
    "libcoral-light.dylib": (b"BrightnessSystemClient", b"DisplayBrightness", b"hw.backlight.level", b"hw.backlight.auto", *DICTATION),
    "libcoral-poster.dylib": (b"PosterBoard", b"com.apple.MercuryPoster",
                              b"com.apple.WallpaperKit.CollectionsPoster", b"kern.bootargs", b"kern.hakios.coral_metal",
                              b"initialPosterConfigurationsWithModelCoordinatorProvider:role:"),
    "libcoral-wallpaper.dylib": (b"CollectionsPoster", b"renderInContext:", b"allContexts"),
    "libcoral-location.dylib": (b"locationd", b"kern.hakios.motion", b"fairplayd"),
    "libcoral-gnss.dylib": (b"kern.hakios.gnss_run", b"kern.hakios.gnss_inject", b"/usr/lib/libolaf.dylib", b"newGnssDevice",
                            b"kern.hakios.sensors_note"),
    "libcoral-network.dylib": (b"configd", b"SCNetworkSetEstablishDefaultInterfaceConfiguration", b"kern.hakios.sensors_note"),
    "libcoral-bluetooth.dylib": (b"com.apple.BlueTool", b"hakios-bt-firmware-loaded", b"kern.hakios.sensors_note"),
    "libcoral-capture.dylib": (b"/dev/hakios-camera", b"BWFigCaptureDeviceVendor", b"BWPreviewStitcherNode",
                               b"/dev/hakios-venus", b"VTRegisterVideoEncoderWithInfo", b"kern.hakios.sensors_note"),
    "libcoral-video.dylib": (b"/dev/hakios-venus", b"VTRegisterVideoDecoderWithInfo",
                             b"VTDecoderSessionGetPixelBufferPool", b"kern.hakios.sensors_note"),
    "libcoral-media.dylib": (b"mediaplaybackd", b"/dev/hakios-venus", b"VTRegisterVideoEncoderWithInfo", b"kern.hakios.sensors_note"),
    "libcoral-viewfinder.dylib": (b"AVCaptureVideoPreviewLayer", b"CAMCaptureCapabilities", b"kern.hakios.sensors_note", *DICTATION),
    "libcoral-apps.dylib": (b"/private/var/db/coral-compass", b"kern.hakios.sensors_note", *DICTATION),
}
# They report nothing to the kernel's display log. The last ten have the sensors' or their own.
SILENT = {"libcoral-light.dylib", "libcoral-location.dylib", "libcoral-gnss.dylib", "libcoral-network.dylib",
          "libcoral-bluetooth.dylib", "libcoral-capture.dylib", "libcoral-video.dylib", "libcoral-media.dylib",
          "libcoral-viewfinder.dylib", "libcoral-apps.dylib"}
LOCK = (b"SBLockdownManager", b"_setupActivationState", b"SBSetupManager", b"_setSetupRequiredReason:",
        b"SBDisallowGlassTime", b"BSUIVibrancyEffectViewDisabled", b"kern.hakios.coral_metal",
        b"SBHClockApplicationIconImageView", b"sweepsSecondHand", b"kern.hakios.sensors_note", *DICTATION)
IDLE = (b"SBBacklightIdleTimer", b"_effectiveTimeoutForBaseTimeout:", b"five minutes later")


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
    if not any(src.iterdir()):
        # tools/rebuild_disk.py has moved them there for good.
        result = json.loads((root.parent.parent / "inputs.json").read_text())["apps"]
        if len(set(result)) != 50 or any(not (dest / name / "Info.plist").is_file() for name in result):
            raise ValueError("The rebuilt disk lacks an application")
        return result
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
        for label, (program, service) in ABSENT.items():
            job = jobs[f"/System/Library/LaunchDaemons/{label}.plist"]
            rules = policy["Version4"]["Daemon"]["Override"].get(label, {})
            if (job.get("Label") != label or program not in (job.get("Program"), *job.get("ProgramArguments", [])[:1])
                    or service not in job.get("MachServices", {})
                    or job.get("DisableAllowed", True) is not True or rules.get("DisableAllowed", True) is not True
                    or sum(j.get("Label") == label for j in jobs.values()) != 1):
                raise ValueError(f"Unexpected job or policy: {label}")
            disabled[label] = True
    return plistlib.dumps(disabled, fmt=plistlib.FMT_BINARY)


# The rewrite switch is the only word that may stand between the two.
POWERLOG_ARGS = rb"exec_log=PerfPowerServices (coral_rewrite=[01] )?exec_deny=PerfPowerServices,driverkitd "


def check_powerlog(root, stage, image, enabled, watchdog_trial=False):
    marker = b"CORAL WD OVERLAY PASS" if watchdog_trial else b"CORAL POWERLOG PREFERENCES PASS"
    if (watchdog_trial and not enabled) or any(stage.count(k.encode()) != int(watchdog_trial) for k in (WATCHDOG, *ABSENT)):
        raise ValueError("Unexpected watchdog or service preference")
    target = POWERLOG_PATH.encode()
    if any(stage.count(k) != int(enabled) for k in (target + b"\0", b"disabled.plist", marker,
                                                    POWERLOG.encode())):
        raise ValueError("Unexpected PowerLog preference markers")
    if enabled:
        parent = target.rsplit(b"/", 1)[0]
        if (stage.count(parent + b"\0") != 1 + int(watchdog_trial) or
                stage.count(powerlog_preferences(root, watchdog_trial)) != 1 or
                not re.search(POWERLOG_ARGS, image)):
            raise ValueError("PowerLog override or execution trace mismatch")


def generate(root, header, setup_done, powerlog_off=False, watchdog_trial=False, lock=False):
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
    if lock and not powerlog_off:
        raise ValueError("Lock screen files require the Pixel Data profile")
    override = powerlog_preferences(root, watchdog_trial) if powerlog_off else None
    wallpaper = wallpaper_defaults(root) if lock else None
    with header.open("x") as f:
        f.write(array("pixel_thermal", profile))
        if setup_done and not watchdog_trial:
            f.write(array("pixel_setup", setup_preferences()))
        if override:
            f.write(array("pixel_powerlog", override))
        if wallpaper:
            f.write(array("pixel_wallpaper", wallpaper))
        # No pointers or linker fixups in the freestanding first process.
        f.write("static const char pixel_apps[][96]={\n")
        for name in apps:
            f.write(f'    "{name}",\n')
        f.write("};\n")
    if lock and not any((root / "Library/Wallpaper").rglob("*7370*")):
        print("NOTE: no file name with 7370 below /Library/Wallpaper. Confirm where this restore keeps Stripe Yellow")
    print(f"Pixel thermal profile, 26 measured products, {len(apps)} app aliases, setup_done={setup_done}, lock={lock}")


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


def check_display(stage, kernel, libraries, lock=False, extend_idle=False):
    """Exactly the listed libraries, each with its one program, and nothing else."""
    log = b"kern.hakios.coral_display\0"
    marker = b"CORAL DISPLAY PROFILE PASS"
    folder = inject.FOLDER.encode()
    named = set(re.findall(re.escape(folder) + rb"lib[^\0 ;]*", stage))
    if libraries is None:
        if lock or extend_idle or named or any(m in stage for m in (marker, b"kern.exec_inject\0", log)):
            raise ValueError("Unexpected display component")
        return
    entries = inject.selected(lock)
    profile = inject.profile(entries).encode() + b"\0"
    if set(libraries) != {x.library for x in entries} or named != {folder + x.library.encode() for x in entries}:
        raise ValueError("Missing or extra inserted library")
    if (any(stage.count(m) != 1 for m in (profile, marker, b"kern.exec_inject\0"))
            or stage.count(log) != len([x for x in entries if x.library not in SILENT])
            or any(stage.count(folder + x.library.encode() + b" ") != 1 for x in entries)):
        raise ValueError("Expected one program for each inserted library")
    # Mach-O 64, arm64e, MH_DYLIB. Check the code retrieved from APFS,
    # independent of the compiler output and the signed job list.
    magic = bytes.fromhex("cffaedfe 0c000001 02000080 06000000")
    if stage.count(magic) != len(entries):
        raise ValueError("Unlisted arm64e library in the stage")
    for entry in entries:
        library = libraries[entry.library]
        if not library.startswith(magic):
            raise ValueError("Expected an arm64e display library")
        wanted = CONTENTS[entry.library]
        silent = entry.library in SILENT
        if (stage.count(library) != 1 or (log in library) == silent
                or (b"hw.backlight.power" in library) != (entry.library == "libcoral-display.dylib")
                or any(m + b"\0" not in library for m in (folder + entry.library.encode(), *wanted))):
            raise ValueError(f"{entry.library} mismatch")
    main = libraries["libcoral-display.dylib"]
    if any((token in main) != extend_idle for token in IDLE) or any((token + b"\0" in main) != lock for token in LOCK):
        raise ValueError("SpringBoard library does not match the profile")
    if (b"coral_display\0" not in kernel or marker not in kernel
            or any(x.program.encode() + b"\0" not in kernel for x in entries if x.library not in SILENT)):
        raise ValueError("Display library or observer mismatch")


def wallpaper_defaults(root):
    """The restore's own list with a default that CoreAnimation draws without Metal."""
    path = root / WALLPAPER.lstrip("/")
    if path.is_symlink() or path.parent.is_symlink() or not path.is_file():
        raise ValueError("Missing default wallpaper list")
    data = plistlib.loads(path.read_bytes())
    old = data.get("default") if isinstance(data, dict) else None
    if (not isinstance(old, dict) or not isinstance(old.get("wallpaperIdentifier"), int)
            or not isinstance(old.get("collectionIdentifier"), str) or old == STRIPE):
        raise ValueError("Unexpected default wallpaper list")
    data["default"] = dict(STRIPE)
    result = plistlib.dumps(data, fmt=plistlib.FMT_BINARY)
    if len(result) > 16384:
        raise ValueError("Default wallpaper list is too large")
    return result


def check_lock(root, stage, enabled):
    """The Stripe default and the one-time poster rename, or no trace of them."""
    folder, name = WALLPAPER.encode().rsplit(b"/", 1)
    markers = (WALLPAPER.encode() + b"\0", folder + b"\0", name, b"CORAL WALLPAPER DEFAULT PASS",
               b"/PRBPosterExtensionDataStore\0", b"/PRBPosterExtensionDataStore.before-coral\0",
               b"/private/var/.coral-poster\0", b"CORAL POSTER STORE ASIDE",
               b"/Library/Caches/com.apple.MobileGestalt.plist\0", b"CORAL SCREEN CACHE DROPPED\n")
    if any(stage.count(m) != int(enabled) for m in markers):
        raise ValueError("Unexpected lock screen files in stage")
    if enabled and stage.count(wallpaper_defaults(root)) != 1:
        raise ValueError("Wrong default wallpaper in stage")


def check_screen(image, native):
    """Only the loader names the artwork class, and only for the iPhone's screen."""
    if image.count(b"artwork-device-subtype\0") != int(not native):
        raise ValueError("Loader does not report the selected screen")


def check_metal(stage, kernel, image, bundle, clients=""):
    """The Metal plug-in of the stage, who may use it, and nothing of it in other images."""
    lines = [b"CORAL METAL ON\n", b"/System/Library/Extensions/HakiosMetal.bundle\0",
             b"/private/var/db/hakios-metal-cache/trial\0"]
    # Either a stage that stops without Metal or one that can go on in software
    lines += [b"CORAL METAL REQUIRED\n"] if b"CORAL METAL REQUIRED\n" in stage else [
        b"CORAL METAL HELD BACK\n", b"CORAL METAL NOT NAMED\n"]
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
          libraries=None, powerlog_off=False, watchdog_trial=False, lock=False, native_screen=False,
          metal=None, metal_clients=""):
    """Check the shipped bytes independently of generated C headers."""
    if not stage or not kernel or image.count(stage) != 1 or image.count(kernel) != 1:
        raise ValueError("Image does not contain the exact stage and kernel")
    check_volume_version(stage, current, migration_seed)
    if libraries is not None and (not setup_done or current or migration_seed):
        raise ValueError("Display profile requires fresh data with Setup preferences")
    check_display(stage, kernel, libraries, lock, watchdog_trial)
    check_lock(root, stage, lock)
    check_screen(image, native_screen)
    if lock and not powerlog_off:
        raise ValueError("Lock screen files require the Pixel Data profile")
    if watchdog_trial and not lock:
        raise ValueError("Watchdog comparison requires the lock screen libraries")
    if powerlog_off and libraries is None:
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
          f"current_var={current}, migration_seed={migration_seed}, "
          f"libraries={','.join(libraries or ()) or None}, powerlog_off={powerlog_off}, "
          f"watchdog_trial={watchdog_trial}, lock={lock}, screen={'native' if native_screen else 'iphone'}, "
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
    parser.add_argument("--lock", action="store_true", help="lock screen libraries, wallpaper and poster store")
    parser.add_argument("--native-screen", action="store_true", help="expect 1440 x 3040 during audit")
    parser.add_argument("--libraries", type=Path, help="audit the signed components read from the stage")
    parser.add_argument("--metal", type=Path, help="audit the plug-in bundle read from the stage")
    parser.add_argument("--metal-clients", default="", help="expected programs besides backboardd")
    parser.add_argument("--audit", type=Path, nargs=2, metavar=("KERNEL", "IMAGE"))
    args = parser.parse_args()
    if args.audit:
        audit(args.root, args.output_or_stage.read_bytes(), args.audit[0].read_bytes(),
              args.audit[1].read_bytes(), args.setup_done, int(args.output_or_stage.stat().st_mtime),
              args.current_var, args.migration_seed,
              {x.name: x.read_bytes() for x in sorted(args.libraries.iterdir())} if args.libraries else None,
              args.powerlog_off, args.watchdog_trial, args.lock, args.native_screen,
              args.metal, args.metal_clients)
    else:
        if args.current_var or args.migration_seed or args.libraries or args.native_screen or args.metal:
            parser.error("volume checks require --audit")
        generate(args.root, args.output_or_stage, args.setup_done, args.powerlog_off, args.watchdog_trial,
                 args.lock)
