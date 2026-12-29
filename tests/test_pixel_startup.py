"""Firmware-free checks of the optional first-boot data and app list."""
from contextlib import redirect_stdout
from datetime import datetime
import hashlib
import io
from pathlib import Path
import plistlib
import sys
import tempfile
import time
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import pixel_startup as startup


def example():
    rows = [{"4CharCode": key} for key in sorted(startup.UNAVAILABLE)]
    rows.extend({"4CharCode": group + suffix, "requiresWatchDog": True}
                for group in startup.domain_names() for suffix in "afx")
    rows.extend({"4CharCode": f"B{i:03}", "matchName": f"Input {i % 12}"}
                for i in range(18))
    rows.extend({"4CharCode": f"C{i:03}", "synthSensor": True} for i in range(12))
    return {"Sensors": rows, "Policy": {"example": 123}}


MACH = bytes.fromhex("cffaedfe 0c000001 02000080 06000000")
KERNEL = (b"coral_display\0CORAL DISPLAY PROFILE PASS\0SpringBoard\0PosterBoard\0backboardd\0CollectionsPoster\0"
          b"kern.exec_inject")
LOCK_FILES = (b"/Library/Wallpaper\0/Library/Wallpaper/DefaultWallpapers~iphone.plist\0CORAL WALLPAPER DEFAULT PASS\n\0"
              b"/private/var/mobile/Library/Application Support/PRBPosterExtensionDataStore\0"
              b"/private/var/mobile/Library/Application Support/PRBPosterExtensionDataStore.before-coral\0"
              b"/private/var/.coral-poster\0CORAL POSTER STORE ASIDE\n\0"
              b"/x/Library/Caches/com.apple.MobileGestalt.plist\0CORAL SCREEN CACHE DROPPED\n\0")


def libraries(lock=True):
    """Stand-ins with the names the audit looks for. No Apple code."""
    result = {}
    for entry in startup.inject.selected(lock):
        words = [b"/private/preboot/" + entry.library.encode(), b"kern.hakios.coral_display",
                 *startup.CONTENTS[entry.library]]
        if lock and entry.program == "SpringBoard":
            words.extend(startup.LOCK)
        result[entry.library] = MACH + b"\0".join(words) + b"\0"
    return result


def inserted(libs, lock=True, skip=None):
    entries = [x for x in startup.inject.selected(lock) if x.library != skip]
    return (startup.inject.profile(entries).encode() + b"\0kern.exec_inject\0CORAL DISPLAY PROFILE PASS\n\0" +
            b"\xff".join(libs.values()))


def wallpaper(root):
    path = root / startup.WALLPAPER.lstrip("/")
    path.parent.mkdir(parents=True)
    path.write_bytes(plistlib.dumps({"default": {"wallpaperIdentifier": 7565, "collectionIdentifier": "TEST"},
                                     "other": [1, 2]}))
    return path


def profile(data):
    raw = plistlib.dumps(data)
    with patch.object(startup, "PROFILE", hashlib.sha256(raw).hexdigest()):
        return plistlib.loads(startup.pixel_profile(raw))


class PixelStartup(unittest.TestCase):
    def test_powerlog_override(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            label = "com.apple.PerfPowerServices"
            path = f"/System/Library/LaunchDaemons/{label}.plist"
            location = root / startup.POWERLOG_PATH.lstrip("/")
            location.parent.mkdir(parents=True)
            meta = root / "System/Library/LaunchDaemons/com.apple.jetsamproperties.N104.plist"
            meta.parent.mkdir(parents=True)
            cache = root / "System/Library/xpc/launchd.plist"
            cache.parent.mkdir()
            job = {"Label": label, "KeepAlive": True, "ProgramArguments": ["/usr/libexec/PerfPowerServices"],
                   "MachServices": dict.fromkeys(startup.POWERLOG_ENDPOINTS, True)}

            def write(other=None, policy=None, **opts):
                jobs = {path: dict(job, **opts), **(other or {})}
                cache.write_bytes(plistlib.dumps({"LaunchDaemons": jobs}))
                props = {"Version4": {"Daemon": {"Override": {label: policy or {}}}}}
                meta.write_bytes(plistlib.dumps(props))

            write()
            original = cache.read_bytes()
            data = startup.powerlog_preferences(root)
            self.assertEqual(plistlib.loads(data), {label: True})
            self.assertFalse(location.exists())
            self.assertEqual(cache.read_bytes(), original)
            directory = b"/private/var/db/com.apple.xpc.launchd"
            stage = (directory + b"\0" + directory + b"/disabled.plist\0" +
                     b"CORAL POWERLOG PREFERENCES PASS\n" + data)
            args = b" exec_log=PerfPowerServices exec_deny=PerfPowerServices,driverkitd "
            startup.check_powerlog(root, stage, args, True)
            for word, good in ((b"coral_rewrite=1 ", True), (b"coral_rewrite=0 ", True),
                               (b"coral_rewrite=2 ", False), (b"exec_deny=x ", False)):
                line = args.replace(b"exec_deny", word + b"exec_deny", 1)
                if good:
                    startup.check_powerlog(root, stage, line, True)
                else:
                    with self.assertRaises(ValueError):
                        startup.check_powerlog(root, stage, line, True)
            startup.check_powerlog(root, b"", b"", False)
            for bad, command, on in ((stage, args, False), (stage + data, args, True),
                                     (stage, b"", True), (b"", args, True),
                                     (stage.replace(data, plistlib.dumps({label: False})), args, True),
                                     (stage.replace(data, plistlib.dumps({label: True,
                                             "com.apple.watchdogd": True})), args, True)):
                with self.assertRaises(ValueError):
                    startup.check_powerlog(root, bad, command, on)
            for options in (dict(Disabled=True), dict(KeepAlive=False), dict(DisableAllowed=False),
                            dict(MachServices={}), dict(Label="com.apple.PerfPowerServicesExtended"),
                            dict(other={"/other": job}), dict(policy={"DisableAllowed": False})):
                write(**options)
                with self.assertRaises(ValueError):
                    startup.powerlog_preferences(root)
            write()
            location.write_bytes(b"old")
            with self.assertRaises(ValueError):
                startup.powerlog_preferences(root)
            self.assertEqual(location.read_bytes(), b"old")

    def test_display_scope(self):
        libs = libraries(lock=False)
        library = libs["libcoral-display.dylib"]
        name = b"/private/preboot/libcoral-display.dylib"
        config = name + b" SpringBoard\0kern.exec_inject\0CORAL DISPLAY PROFILE PASS"
        startup.check_display(b"ordinary", KERNEL, None)
        startup.check_display(config + library, KERNEL, libs)
        for altered in (config, config.replace(b"SpringBoard", b"SpringBoard backboardd"),
                        config + library * 2, config + library + name + b" another-job"):
            with self.assertRaises(ValueError):
                startup.check_display(altered, KERNEL, libs)
        for altered in (library[1:], library + b"hw.backlight.power", library + b"SBBacklightIdleTimer",
                        library + b"SBLockdownManager\0"):
            with self.assertRaises(ValueError):
                startup.check_display(config + altered, KERNEL, {"libcoral-display.dylib": altered})
        with self.assertRaises(ValueError):
            startup.check_display(config + library, b"", libs)
        with self.assertRaises(ValueError):
            startup.check_display(config + library, KERNEL, None)

    def test_lock_screen_libraries(self):
        libs = libraries()
        stage = inserted(libs)
        startup.check_display(stage, KERNEL, libs, lock=True)
        # The old single-library stage, and a lock stage audited as one.
        for wrong, options in ((inserted(libraries(False), False), dict(lock=True)), (stage, dict(lock=False)),
                               (stage, dict(lock=True, extend_idle=True))):
            with self.assertRaises(ValueError):
                startup.check_display(wrong, KERNEL, libs, **options)
        with self.assertRaises(ValueError):
            startup.check_display(b"", KERNEL, None, lock=True)
        for name, data in libs.items():
            program = {x.library: x.program for x in startup.inject.selected(True)}[name].encode()
            path = b"/private/preboot/" + name.encode()
            fewer = {k: v for k, v in libs.items() if k != name}
            cases = {
                "missing from the audit": (stage, fewer),
                "missing from the stage": (stage.replace(data, b""), libs),
                "twice": (stage + data, libs),
                "not in the profile": (inserted(libs, skip=name), libs),
                "misnamed target": (stage.replace(program + b";", program + b"x;")
                                    .replace(program + b"\0kern", program + b"x\0kern"), libs),
                "changed code": (stage, {**libs, name: data + b"x"}),
                "other architecture": (stage.replace(data, data.replace(b"\x80\x06", b"\x00\x06", 1)),
                                       {**libs, name: data.replace(b"\x80\x06", b"\x00\x06", 1)}),
                "other install name": (stage.replace(path + b"\0", path + b"2\0"),
                                       {**libs, name: data.replace(path + b"\0", path + b"2\0")}),
            }
            for case, (image, given) in cases.items():
                with self.subTest(library=name, case=case), self.assertRaises(ValueError):
                    startup.check_display(image, KERNEL, given, lock=True)
            for text in startup.CONTENTS[name]:
                changed = data.replace(text + b"\0", b"\0")
                with self.subTest(library=name, text=text), self.assertRaises(ValueError):
                    startup.check_display(stage.replace(data, changed), KERNEL, {**libs, name: changed}, lock=True)
        extra = MACH + b"/private/preboot/libcoral-extra.dylib\0"
        for wrong, given in ((stage + extra, libs), (stage + extra, {**libs, "libcoral-extra.dylib": extra}),
                             (stage + MACH + b"unnamed", libs), (stage + b"/private/preboot/libother.dylib", libs)):
            with self.assertRaises(ValueError):
                startup.check_display(wrong, KERNEL, given, lock=True)
        for program in (b"PosterBoard", b"backboardd", b"SpringBoard"):
            with self.assertRaises(ValueError):
                startup.check_display(stage, KERNEL.replace(program, b""), libs, lock=True)

    def test_every_listed_library_has_an_audit(self):
        self.assertEqual({x.library for x in startup.inject.selected(True)}, set(startup.CONTENTS))

    def test_wallpaper_and_poster_store(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            path = wallpaper(root)
            original = path.read_bytes()
            data = plistlib.loads(startup.wallpaper_defaults(root))
            self.assertEqual(data["default"], startup.STRIPE)
            self.assertEqual(data["other"], [1, 2])
            self.assertEqual(path.read_bytes(), original)
            stage = LOCK_FILES + startup.wallpaper_defaults(root)
            startup.check_lock(root, stage, True)
            startup.check_lock(root, b"ordinary", False)
            for wrong, enabled in ((stage, False), (b"", True), (stage * 2, True), (LOCK_FILES, True),
                                   (LOCK_FILES + original, True), (stage + startup.wallpaper_defaults(root), True),
                                   (stage.replace(b".coral-poster", b".coral-posted"), True),
                                   (stage.replace(b".before-coral", b""), True)):
                with self.assertRaises(ValueError):
                    startup.check_lock(root, wrong, enabled)
            for wrong in (dict(other=1), dict(default=7565), dict(default=dict(wallpaperIdentifier="7565")),
                          dict(default=startup.STRIPE), [1], dict(default=dict(wallpaperIdentifier=7565))):
                path.write_bytes(plistlib.dumps(wrong))
                with self.subTest(wrong=wrong), self.assertRaises(ValueError):
                    startup.wallpaper_defaults(root)
            path.unlink()
            with self.assertRaises(ValueError):
                startup.wallpaper_defaults(root)

    def test_screen(self):
        startup.check_screen(b"artwork-device-subtype\0", False)
        startup.check_screen(b"artwork-scale-factor\0", True)
        for image, native in ((b"", False), (b"artwork-device-subtype\0", True),
                              (b"artwork-device-subtype\0" * 2, False)):
            with self.assertRaises(ValueError):
                startup.check_screen(image, native)

    def test_profile(self):
        original = example()
        result = profile(original)
        self.assertEqual(result["Policy"], original["Policy"])
        rows = {row["4CharCode"]: row for row in result["Sensors"]}
        self.assertEqual(len(rows), 62)
        self.assertEqual(list(rows), [row["4CharCode"] for row in original["Sensors"]])
        for row in original["Sensors"]:
            if row["4CharCode"] in startup.UNAVAILABLE:
                self.assertEqual(rows[row["4CharCode"]], dict(row, requiresWatchDog=False))
        for row in original["Sensors"][-30:]:
            self.assertEqual(rows[row["4CharCode"]], row)
        for group, name in startup.domain_names().items():
            for suffix, prefix in zip("afx", ("Avg: ", "Avg: ", "Max: ")):
                self.assertEqual(rows[group + suffix]["matchName"], prefix + name)
                self.assertTrue(rows[group + suffix]["requiresWatchDog"])

    def test_wrong_version_or_incomplete_profile(self):
        with self.assertRaisesRegex(ValueError, "original"):
            startup.pixel_profile(plistlib.dumps(example()))
        data = example()
        data["Sensors"].pop()
        with self.assertRaisesRegex(ValueError, "count"):
            profile(data)
        data = example()
        data["Sensors"][-13]["requiresWatchDog"] = False
        with self.assertRaisesRegex(ValueError, "Unsupervised"):
            profile(data)

    def test_preferences(self):
        prefs = plistlib.loads(startup.setup_preferences())
        self.assertIsInstance(prefs.pop("SetupLastExit"), datetime)
        self.assertEqual(prefs, dict(SetupDone=True, SetupFinishedAllSteps=True,
                                    SetupVersion=99, ForceNoBuddy=True, SetupState="SetupUsingAssistant"))

    def test_migration_seed_is_exact_and_opt_in(self):
        marker = b"CORAL STAGE fresh var version ready"
        seed = b"CORAL STAGE migration result seeded"
        values = {"LastSystemVersion": "24B156",
                  "DMLastMigrationResults": {"success": True, "buildVersion": "24B156"}}
        data = plistlib.dumps(values, fmt=plistlib.FMT_BINARY)
        stage = marker + seed + data
        startup.check_volume_version(stage, True, True)
        for current, enabled in ((False, False), (False, True), (True, False)):
            with self.assertRaises(ValueError):
                startup.check_volume_version(stage, current, enabled)
        for bad in (data, marker + data, stage + data, stage.replace(b"24B156", b"24B119"),
                    stage + b"DMLastMigrationResults"):
            with self.assertRaises(ValueError):
                startup.check_volume_version(bad, True, True)
        for key, value in (("success", False), ("success", 1), ("buildVersion", "24B119")):
            record = dict(values["DMLastMigrationResults"], **{key: value})
            tampered = plistlib.dumps(dict(values, DMLastMigrationResults=record), fmt=plistlib.FMT_BINARY)
            with self.assertRaises(ValueError):
                startup.check_volume_version(marker + seed + tampered, True, True)

    def test_fresh_version_is_independent_from_setup(self):
        marker = b"CORAL STAGE fresh var version ready"
        data = plistlib.dumps({"LastSystemVersion": "24B156"}, fmt=plistlib.FMT_BINARY)
        startup.check_volume_version(data + marker, True)
        startup.check_volume_version(startup.setup_preferences(), False)
        for bad in (marker, data, data + marker + b"DMLastMigrationResults",
                    data.replace(b"24B156", b"24B119") + marker, marker + data * 2):
            with self.assertRaisesRegex(ValueError, "volume version"):
                startup.check_volume_version(bad, True)
        with self.assertRaisesRegex(ValueError, "volume version"):
            startup.check_volume_version(data + marker, False)

    def test_data_profiles_carry_every_piece(self):
        """The whole audit for data-init and data-trace (one stage), then data-no-watchdog."""
        with tempfile.TemporaryDirectory() as td, redirect_stdout(io.StringIO()):
            root = Path(td)
            raw = plistlib.dumps(example())
            jobs, rules = {}, {}
            for label, program, extra in (
                    (startup.POWERLOG, "PerfPowerServices", dict(KeepAlive=True, MachServices=dict.fromkeys(
                        startup.POWERLOG_ENDPOINTS, True))),
                    (startup.WATCHDOG, "watchdogd", dict(LaunchEvents={"com.apple.iokit.matching": {
                        "com.apple.driver.watchdog": {"IOProviderClass": "IOWatchdog"}}}))):
                jobs[f"/System/Library/LaunchDaemons/{label}.plist"] = dict(
                    Label=label, ProgramArguments=["/usr/libexec/" + program], **extra)
                rules[label] = {}
            for name, data in (("System/Library/ThermalMonitor/N104AP-Info.plist", raw),
                               ("System/Library/xpc/launchd.plist", plistlib.dumps({"LaunchDaemons": jobs})),
                               ("System/Library/LaunchDaemons/com.apple.jetsamproperties.N104.plist",
                                plistlib.dumps({"Version4": {"Daemon": {"Override": rules}}}))):
                (root / name).parent.mkdir(parents=True)
                (root / name).write_bytes(data)
            (root / startup.POWERLOG_PATH.lstrip("/")).parent.mkdir(parents=True)
            (root / "Applications").mkdir()
            for i in range(50):
                app = root / f"private/var/staged_system_apps/App{i}.app"
                app.mkdir(parents=True)
                (app / "Info.plist").write_bytes(plistlib.dumps({"CFBundleIdentifier": f"test.{i}"}))
            wallpaper(root)
            epoch = int(time.time()) + 5
            with patch.object(startup, "PROFILE", hashlib.sha256(raw).hexdigest()):
                thermal = startup.pixel_profile(raw)
                products = b"".join(row["matchName"].encode() + b"\0" for row in plistlib.loads(thermal)["Sensors"]
                                    if row.get("matchName"))
                for trial in (False, True):
                    header = root / f"lock-{trial}.h"
                    startup.generate(root, header, True, True, trial, True)
                    self.assertEqual(header.read_text().count("pixel_wallpaper[]"), 1)
                    libs = libraries()
                    if trial:
                        libs["libcoral-display.dylib"] += b"\0".join(startup.IDLE)
                    pieces = {
                        "libraries": inserted(libs), "thermal": thermal, "host": b"CORAL HOST UUID PASS\0"
                        b"CORAL HOST UUID UNAVAILABLE\0", "lock files": LOCK_FILES,
                        "wallpaper": startup.wallpaper_defaults(root),
                        "apps": b"".join(x.encode().ljust(96, b"\0") for x in startup.aliases(root)),
                        "powerlog": b"/private/var/db/com.apple.xpc.launchd\0" * (1 + trial) +
                        startup.POWERLOG_PATH.encode() + b"\0" + startup.powerlog_preferences(root, trial) +
                        (b"CORAL WD OVERLAY PASS\0" if trial else b"CORAL POWERLOG PREFERENCES PASS\0")}
                    if not trial:
                        pieces["setup"] = (b"CORAL SETUP PREFERENCES PASS\0com.apple.purplebuddy.plist\0" +
                                           startup.setup_preferences())
                    kernel = KERNEL + products + (b"CORAL TRIAL NO IOWATCHDOG\0CORAL WD OVERLAY PASS\0" if trial else b"")

                    def check(parts, screen=True, **options):
                        stage = b"|".join(parts)
                        image = (kernel + b"|" + stage + (b"artwork-device-subtype\0" if screen else b"") +
                                 b"exec_log=PerfPowerServices exec_deny=PerfPowerServices,driverkitd ")
                        given = dict(libraries=libs, powerlog_off=True, watchdog_trial=trial, lock=True)
                        startup.audit(root, stage, kernel, image, True, epoch, **{**given, **options})
                    check(pieces.values())
                    check(pieces.values(), screen=False, native_screen=True)
                    for name in pieces:
                        with self.subTest(trial=trial, missing=name), self.assertRaises(ValueError):
                            check([v for k, v in pieces.items() if k != name])
                        if name != "powerlog":
                            with self.subTest(trial=trial, twice=name), self.assertRaises(ValueError):
                                check([*pieces.values(), pieces[name]])
                    for options in (dict(lock=False), dict(libraries=None), dict(powerlog_off=False),
                                    dict(watchdog_trial=not trial), dict(screen=False), dict(native_screen=True)):
                        with self.subTest(trial=trial, options=options), self.assertRaises(ValueError):
                            check(pieces.values(), **options)

    def test_opt_in_and_app_list(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            src = root / "private/var/staged_system_apps"
            dest = root / "Applications"
            dest.mkdir()
            folder = root / "System/Library/ThermalMonitor"
            folder.mkdir(parents=True)
            raw = plistlib.dumps(example())
            (folder / "N104AP-Info.plist").write_bytes(raw)
            for i in range(50):
                app = src / f"App{i}.app"
                app.mkdir(parents=True)
                (app / "Info.plist").write_bytes(plistlib.dumps({"CFBundleIdentifier": f"test.{i}"}))
            with patch.object(startup, "PROFILE", hashlib.sha256(raw).hexdigest()), redirect_stdout(io.StringIO()):
                profile_bytes = startup.pixel_profile(raw)
                products = {row["matchName"] for row in plistlib.loads(profile_bytes)["Sensors"]
                            if not row.get("synthSensor") and row["4CharCode"] not in startup.UNAVAILABLE}
                kernel = b"".join(name.encode() + b"\0" for name in sorted(products))
                apps = b"".join(name.encode().ljust(96, b"\0") for name in startup.aliases(root))
                for enabled in (False, True):
                    header = root / f"config-{enabled}.h"
                    startup.generate(root, header, enabled)
                    text = header.read_text()
                    self.assertEqual(text.count('.app",'), 50)
                    self.assertEqual("pixel_setup[]" in text, enabled)
                    with self.assertRaises(FileExistsError):
                        startup.generate(root, header, enabled)
                    stage = profile_bytes + apps + b"CORAL HOST UUID PASS\0CORAL HOST UUID UNAVAILABLE\0"
                    if enabled:
                        stage += b"CORAL SETUP PREFERENCES PASS\0com.apple.purplebuddy.plist\0"
                        stage += startup.setup_preferences()
                    image = kernel + stage + b"artwork-device-subtype\0"
                    epoch = int(time.time())
                    startup.audit(root, stage, kernel, image, enabled, epoch)
                    for wrong in (stage.replace(b"UUID PASS", b"UUID GONE"), stage+b"/ByHost/com.apple.migration."):
                        with self.assertRaisesRegex(ValueError, "host"):
                            startup.audit(root, wrong, kernel, kernel + wrong + b"artwork-device-subtype\0", enabled, epoch)
                    with self.assertRaisesRegex(ValueError, "Setup option"):
                        startup.audit(root, stage, kernel, image, not enabled, epoch)
                    with self.assertRaisesRegex(ValueError, "stage and kernel"):
                        startup.audit(root, stage, kernel, image.replace(stage, stage[:-1]), enabled, epoch)
                    with self.assertRaisesRegex(ValueError, "selected screen"):
                        startup.audit(root, stage, kernel, image, enabled, epoch, native_screen=True)
                    with self.assertRaisesRegex(ValueError, "product missing"):
                        startup.audit(root, stage, kernel[1:], image, enabled, epoch)
                    if enabled:
                        with self.assertRaisesRegex(ValueError, "boot calendar"):
                            startup.audit(root, stage, kernel, image, enabled, 1)
                        altered = stage.replace(b"ForceNoBuddy", b"OtherSetting")
                        with self.assertRaisesRegex(ValueError, "Unexpected Setup"):
                            startup.audit(root, altered, kernel, kernel + altered + b"artwork-device-subtype\0",
                                          enabled, epoch)
            (dest / "app0.app").mkdir()
            with self.assertRaisesRegex(ValueError, "conflicting"):
                startup.aliases(root)
            (dest / "app0.app").rmdir()
            app.rename(src / "last")
            with self.assertRaisesRegex(ValueError, "50"):
                startup.aliases(root)
            app.symlink_to(src / "last", target_is_directory=True)
            with self.assertRaisesRegex(ValueError, "Invalid"):
                startup.aliases(root)


if __name__ == "__main__":
    unittest.main()
