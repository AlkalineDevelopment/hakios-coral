"""Firmware-free checks of the optional first-boot data and app list."""
from contextlib import redirect_stdout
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
KERNEL = (b"coral_display\0CORAL DISPLAY PROFILE PASS\0SpringBoard\0PosterBoard\0backboardd\0CollectionsPoster\0Spotlight\0"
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
        words = [b"/private/preboot/" + entry.library.encode(), *startup.CONTENTS[entry.library]]
        if entry.library not in startup.SILENT:
            words.append(b"kern.hakios.coral_display")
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

    def test_data_profiles_carry_every_piece(self):
        """The whole audit for data-init and data-trace (one stage), then data-no-watchdog."""
        with tempfile.TemporaryDirectory() as td, redirect_stdout(io.StringIO()):
            root = Path(td)
            raw = plistlib.dumps(example())
            jobs, rules = {}, {}
            for label, program, extra in (
                    (startup.POWERLOG, "libexec/PerfPowerServices", dict(KeepAlive=True, MachServices=dict.fromkeys(
                        startup.POWERLOG_ENDPOINTS, True))),
                    (startup.WATCHDOG, "libexec/watchdogd", dict(LaunchEvents={"com.apple.iokit.matching": {
                        "com.apple.driver.watchdog": {"IOProviderClass": "IOWatchdog"}}})),
                    *((label, program.removeprefix("/usr/"), dict(MachServices={service: True}))
                      for label, (program, service) in startup.ABSENT.items())):
                jobs[f"/System/Library/LaunchDaemons/{label}.plist"] = dict(
                    Label=label, ProgramArguments=["/usr/" + program], **extra)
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

if __name__ == "__main__":
    unittest.main()
