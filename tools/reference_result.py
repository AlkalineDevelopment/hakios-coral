#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Validate the isolated virtual hardware, serialized checkpoints and captures."""

import argparse
import json
import os
import re
from pathlib import Path

from ios_inputs import digest
from ios_log import outcome
from ios_sparse import containers, trace_blocks
from ipsw_inventory import KNOWN
from vm_evidence import capture_info, report


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def inputs(base, build):
    receipt = json.loads((base / "inputs.json").read_text())
    disk = base / "test/system.apfs"
    require(receipt["archive"] == KNOWN[build][2], "Unexpected release receipt")
    require(disk.is_file() and not disk.is_symlink(), "Missing private disk")
    with disk.open("rb") as stream:
        _, blocks = containers(stream)
    require(digest(disk) == receipt["disk"], "Virtual disk changed since preparation")
    for role in ("root", "os", "app"):
        p = base / "mounted" / role
        require(
            p.is_mount() and os.statvfs(p).f_flag & os.ST_RDONLY,
            f"Missing or writable {role} mount",
        )
    print(f"{build}: private disk digest matches, {blocks} blocks")


def verify_machine(machine, mode):
    for name, expected in {
        "machine": "virt,gic-version=3",
        "cores": "4",
        "memory": "10G",
        "accelerator": "tcg,tb-size=384",
        "cpu": "max,pauth=on" if mode == "boot" else "cortex-a76",
        "network": "isolated",
        "system_disk": "absent" if mode == "control" else "read-only",
    }.items():
        require(machine.get(name) == expected, f"Unexpected {name}")
    expected_devices = {
        "virtio-net-device",
        "virtio-keyboard-device",
        "virtio-tablet-device",
        "virtio-rng-pci",
        "loader",
        "ramfb",
    }
    if mode != "control":
        expected_devices.add("virtio-blk-device")
    require(
        expected_devices == set(machine["devices"])
        and len(machine["devices"]) == len(expected_devices),
        "Device mismatch",
    )


def verify_devices(log):
    first = log.partition("panic(")[0]
    for marker in (
        "UEFI firmware",
        "platform qemu-virt",
        "Darwin Kernel Version 12377.121.6",
        "board: qemu-virt",
        "en0 attached on QEMU's virtio network device",
    ):
        require(marker in first, f"Boot log lacks {marker}")
    require(first.count("virtio-input: device in slot") == 2, "Guest input devices")
    cores = re.findall(r"GenericARMCPU: cpu (\d+) .* registered", first)
    require(sorted(cores) == ["0", "1", "2", "3"], "CPU registration mismatch")
    window = re.search(r"phys window [0-9a-f]+ size ([0-9a-f]+), claim status 0", first)
    require(window and int(window[1], 16) == 0x1F0000000, "Unexpected memory window")
    size = re.search(r"max_mem_actual 0x([0-9a-f]+)", first)
    require(size and int(size[1], 16) == 7935 << 20, "Unexpected usable memory")


def verify_target(log, mode, build):
    """The loader can be built with a placeholder. Check the running guest."""
    first = log.partition("panic(")[0]
    require(
        "identity: from the payload (t8030, 828x1792)\n" in first
        and 'GenericARMPE: platform "N104AP"\n' in first,
        "Missing live iPhone12,1 device tree",
    )
    volumes = re.findall(
        r'^apfs: volume 0 "([^"]+)" of container (\d+) ', first, re.MULTILINE
    )
    require(
        volumes
        == [
            ("Root", "0"),
            (f"RaveB{build}.N104OS", "0"),
            (f"RaveB{build}.N104SystemCryptex", "1"),
            ("AppCryptex", "2"),
        ],
        "Unexpected APFS volume set or release",
    )
    if mode == "boot":
        require(
            re.search(
                r"^libignition: \d+: +hardware target +: n104ap$", first, re.MULTILINE
            ),
            "Apple startup did not report the N104 target",
        )


def verify_run(folder, mode, build):
    hardware = json.loads((folder / "hardware.json").read_text())
    capture = capture_info((folder / "screen.png").read_bytes())
    serial = (folder / "serial.log").read_bytes()
    evidence = report(serial, capture)
    evidence["hardware"] = hardware
    evidence["mode"] = mode
    if mode != "control":
        evidence["build"] = build

    def record():
        (folder / "evidence.json").write_text(json.dumps(evidence, indent=2) + "\n")

    record()  # Retain the initial observation even for an unclassified guest.
    require(capture["status"] == "present", "No complete QEMU capture")
    verify_machine(hardware, mode)
    log = serial.decode(errors="replace").replace("\r", "")
    verify_devices(log)
    if mode == "control":
        require(
            evidence["outcome"] == "control_or_fallback" and not capture["solid"],
            "No open control frame",
        )
        for marker in ("shell_banner", "draw_marker"):
            require(marker in evidence["milestones"], "Missing control marker")
        for marker in (
            "input: waiting for 4 records",
            "touch down finger 0",
            "touch up finger 0",
            "button down volume up",
            "button up volume up",
            "draw: a picture of",
        ):
            _, found, log = log.partition(marker)
            require(found, f"Missing input or display record: {marker}")
        print("PASS: upstream shell, tap, volume button and draw. Control only.")
        return 0

    verify_target(log, mode, build)
    disk = folder / "private/apple" / build / "mounted"
    # For the isolated run, the mount directory is a link to the private input set.
    with (disk.resolve().parent / "test/system.apfs").open("rb") as source:
        starts, blocks = containers(source)
    with (folder / "disk.trace").open(encoding="ascii") as events:
        seen = trace_blocks(events, starts, blocks)
    print(f"{build} {mode}: read {len(seen)} distinct 4 KiB blocks, no traced writes")
    require(
        (folder / "runner.exit").read_text().strip() == "0",
        "Guest timed out or exited. Check the capture and report.",
    )
    status = outcome(log, build, 4)
    require(
        status == ("volumes" if mode == "trace" else "amfi"),
        "Unexpected startup result. Inspect private evidence.",
    )
    evidence["verified"] = {
        "target": "N104AP",
        "readonly_volumes": 3,
        "matched_files": 15,
        "distinct_4k_blocks": len(seen),
        "traced_writes": 0,
        "result": "volumes_pass" if mode == "trace" else "amfi_lookup_stop",
    }
    record()
    if mode == "trace":
        print("PASS: three read-only mounts and 15 file comparisons")
        return 0
    print("STOP: launchd started, cache loader reported missing AMFI. No lock screen.")
    return 3


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("folder", type=Path)
    p.add_argument("mode", choices=("inputs", "control", "trace", "boot"))
    p.add_argument("build", nargs="?", choices=KNOWN)
    args = p.parse_args()
    if (args.mode == "control") != (args.build is None):
        p.error("Supply a build for the inputs, trace and boot modes only")
    if args.mode == "inputs":
        inputs(args.folder, args.build)
    else:
        code = verify_run(args.folder, args.mode, args.build)
        (args.folder / "result.exit").write_text(f"{code}\n")
        raise SystemExit(code)
