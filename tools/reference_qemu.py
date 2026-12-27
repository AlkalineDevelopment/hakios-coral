#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Run upstream QEMU with an isolated NIC and record the observed virtual hardware."""

import json
import os
import sys
from pathlib import Path


def option(args, name):
    return [args[i + 1] for i, a in enumerate(args[:-1]) if a == name]


def isolate(args):
    args = list(args)
    if option(args, "-netdev") != ["user,id=net0"] or any(
        flag in args for flag in ("-nic", "-net", "-redir", "-hostfwd")
    ):
        raise ValueError("Expected one default user-mode NIC without forwarding")
    args[args.index("-netdev") + 1] = "user,id=net0,restrict=on"
    device_options = option(args, "-device")
    devices = [d.partition(",")[0] for d in device_options]
    disks = [d.split(",") for d in option(args, "-drive") if "id=disk0" in d.split(",")]
    if (disks or "virtio-blk-device" in devices) and (
        len(disks) != 1
        or devices.count("virtio-blk-device") != 1
        or "virtio-blk-device,drive=disk0" not in device_options
        or not {"readonly=on", "format=raw", "if=none"}.issubset(disks[0])
        or [v for v in disks[0] if v.startswith("readonly=")] != ["readonly=on"]
    ):
        raise ValueError("Expected one read-only raw disk on the virtio block device")
    info = {
        "network": "isolated",
        "devices": devices,
        "system_disk": "read-only" if "virtio-blk-device" in devices else "absent",
    }
    for field, flag in (
        ("cpu", "-cpu"),
        ("memory", "-m"),
        ("cores", "-smp"),
        ("machine", "-M"),
        ("accelerator", "-accel"),
    ):
        (value,) = option(args, flag)
        info[field] = value
    return args, info


if __name__ == "__main__":
    forwarded, report = isolate(sys.argv[1:])
    with Path(os.environ["REFERENCE_HARDWARE"]).open("x") as out:
        json.dump(report, out, indent=2)
        out.write("\n")
    os.execvp("qemu-system-aarch64", ["qemu-system-aarch64", *forwarded])
