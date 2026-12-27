#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Offline checks for the upstream-only QEMU experiment."""

import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))

from reference_qemu import isolate
from reference_result import verify_devices, verify_machine, verify_target

MACHINE = [
    "-M",
    "virt,gic-version=3",
    "-cpu",
    "cortex-a76",
    "-m",
    "10G",
    "-smp",
    "4",
    "-accel",
    "tcg,tb-size=384",
    "-netdev",
    "user,id=net0",
]
DEVICES = [
    "loader,file=/private/example.bin",
    "virtio-rng-pci",
    "ramfb",
    "virtio-net-device,netdev=net0",
    "virtio-tablet-device",
    "virtio-keyboard-device",
]
CONTROL = MACHINE + [arg for device in DEVICES for arg in ("-device", device)]
DISK = [
    "-drive",
    "file=/private/test,format=raw,if=none,id=disk0,readonly=on",
    "-device",
    "virtio-blk-device,drive=disk0",
]
GUEST = "\n".join(
    [
        "UEFI firmware",
        "platform qemu-virt",
        "phys window a2000000 size 1f0000000, claim status 0",
        "scale_setup: max_mem_actual 0x1eff00000 sane_size",
        "Darwin Kernel Version 12377.121.6",
        "board: qemu-virt",
        "en0 attached on QEMU's virtio network device",
        *(f"virtio-input: device in slot {i}" for i in [30, 31]),
        *(f"GenericARMCPU: cpu {i} (phys id {i}) registered" for i in range(4)),
    ]
)


class ReferenceTests(unittest.TestCase):
    def test_control_and_disk_have_distinct_contracts(self):
        for options, expected in ((CONTROL, "control"), (CONTROL + DISK, "trace")):
            forwarded, observed = isolate(options)
            self.assertIn("user,id=net0,restrict=on", forwarded)
            self.assertNotIn("/private/", str(observed))
            verify_machine(observed, expected)
            with self.assertRaises(ValueError):
                verify_machine(observed, "boot")
        args = [v if v != "cortex-a76" else "max,pauth=on" for v in CONTROL + DISK]
        _, observed = isolate(args)
        verify_machine(observed, "boot")
        with self.assertRaises(ValueError):
            verify_machine(observed, "control")

    def test_bad_topology(self):
        _, info = isolate(CONTROL)
        for change in [
            {"machine": "virt,gic-version=2"},
            {"memory": "6G"},
            {"cores": "8"},
            {"devices": info["devices"][:-1]},
            {"network": "connected"},
        ]:
            with self.subTest(change=change), self.assertRaises(ValueError):
                verify_machine({**info, **change}, "control")

    def test_reject_unsafe_inputs(self):
        for bad in [
            CONTROL + ["-netdev", "user,id=net1"],
            CONTROL + DISK[2:],
            CONTROL + DISK[:2],
            CONTROL + DISK + DISK,
            [
                v.replace("readonly=on", "readonly=on,readonly=off")
                for v in CONTROL + DISK
            ],
            [v.replace("drive=disk0", "drive=other") for v in CONTROL + DISK],
            CONTROL + ["-nic", "user"],
            CONTROL + ["-redir", "tcp:5555::5555"],
            [
                v.replace("user,id=net0", "user,id=net0,hostfwd=tcp::8888-:8888")
                for v in CONTROL
            ],
            [v.replace(",readonly=on", "") for v in CONTROL + DISK],
            [v.replace("readonly=on", "readonly=off") for v in CONTROL + DISK],
        ]:
            with self.subTest(args=bad), self.assertRaises(ValueError):
                isolate(bad)

    def test_live_target_and_build(self):
        target = (
            "identity: from the payload (t8030, 828x1792)\n"
            'GenericARMPE: platform "N104AP"\n'
            'apfs: volume 0 "Root" of container 0 (at 0 MB)\n'
            'apfs: volume 0 "RaveB24B119.N104OS" of container 0 (at 0 MB)\n'
            'apfs: volume 0 "RaveB24B119.N104SystemCryptex" of container 1 (at 8836 MB)\n'
            'apfs: volume 0 "AppCryptex" of container 2 (at 14734 MB)\n'
        )
        boot = target + "libignition: 1:   hardware target     : n104ap\n"
        verify_target(target, "trace", "24B119")
        verify_target(boot, "boot", "24B119")
        verify_target(boot.replace("24B119", "24B156"), "boot", "24B156")
        for bad in (
            target,
            boot.replace("N104AP", "device-tree"),
            boot.replace("from the payload", "placeholder"),
            boot.replace("24B119", "24B156", 1),
            boot.replace("container 2", "container 1"),
            target + "panic(cpu 0)\n" + boot,
        ):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                verify_target(bad, "boot", "24B119")

    def test_evidence_must_precede_panic(self):
        verify_devices(GUEST)
        for key in (
            "UEFI firmware",
            "platform qemu-virt",
            "phys window",
            "max_mem_actual",
            "board: qemu-virt",
            "virtio-input",
            "cpu 3",
        ):
            with self.subTest(key=key), self.assertRaises(ValueError):
                verify_devices(
                    GUEST.replace(key, "omitted") + "\npanic(cpu 0)\n" + GUEST
                )


if __name__ == "__main__":
    unittest.main()
