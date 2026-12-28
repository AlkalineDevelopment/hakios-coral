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
        name = b"/private/preboot/libcoral-display.dylib"
        library = (bytes.fromhex("cffaedfe 0c000001 02000080 06000000") + name +
                   b"\0kern.hakios.coral_display\0BLSHOSDisplayInterface\0"
                   b"transitionToDisplayMode:withDuration:didChangeAlwaysOnBrightnessCurve:\0"
                   b"didCompleteTransitionToDisplayMode:withError:\0")
        kernel = b"coral_display\0CORAL DISPLAY PROFILE PASS"
        config = name + b" SpringBoard\0kern.exec_inject\0CORAL DISPLAY PROFILE PASS"
        startup.check_display(b"ordinary", kernel, None)
        startup.check_display(config + library, kernel, library)
        for altered in (config, config.replace(b"SpringBoard", b"SpringBoard backboardd"),
                        config + library * 2, config + library + name + b" another-job"):
            with self.assertRaises(ValueError):
                startup.check_display(altered, kernel, library)
        for altered in (library[1:], library + b"hw.backlight.power", library + b"SBBacklightIdleTimer"):
            with self.assertRaises(ValueError):
                startup.check_display(config + altered, kernel, altered)
        with self.assertRaises(ValueError):
            startup.check_display(config + library, b"", library)
        with self.assertRaises(ValueError):
            startup.check_display(config + library, kernel, None)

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
                    image = kernel + stage
                    epoch = int(time.time())
                    startup.audit(root, stage, kernel, image, enabled, epoch)
                    for wrong in (stage.replace(b"UUID PASS", b"UUID GONE"), stage+b"/ByHost/com.apple.migration."):
                        with self.assertRaisesRegex(ValueError, "host"):
                            startup.audit(root, wrong, kernel, kernel + wrong, enabled, epoch)
                    with self.assertRaisesRegex(ValueError, "Setup option"):
                        startup.audit(root, stage, kernel, image, not enabled, epoch)
                    with self.assertRaisesRegex(ValueError, "stage and kernel"):
                        startup.audit(root, stage, kernel, image[:-1], enabled, epoch)
                    with self.assertRaisesRegex(ValueError, "product missing"):
                        startup.audit(root, stage, kernel[1:], image, enabled, epoch)
                    if enabled:
                        with self.assertRaisesRegex(ValueError, "boot calendar"):
                            startup.audit(root, stage, kernel, image, enabled, 1)
                        altered = stage.replace(b"ForceNoBuddy", b"OtherSetting")
                        with self.assertRaisesRegex(ValueError, "Unexpected Setup"):
                            startup.audit(root, altered, kernel, kernel + altered, enabled, epoch)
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
