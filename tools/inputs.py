#!/usr/bin/env python3
"""Fetch public AOSP build inputs by revision, verify every byte, and compose board trees."""

import argparse
import base64
import hashlib
import os
import struct
import subprocess
import urllib.request
from pathlib import Path

LAB = Path(os.environ.get("CORAL_LAB", "~/Developer/coral-lab")).expanduser().resolve()
GOOGLE = LAB / "private/google"
DTC = LAB / "refs/dtc"
DTC_SHA = "2d10aa2afe35527728db30b35ec491ecb6959e5c"
CORAL = "device/google/coral-kernel/+/23efa57f3db9093c186a37cfb5138849afe4ccd9"
MKBOOT = "platform/system/tools/mkbootimg/+/6cb944b82c819b691bc21d8228e155f1db07a446"
AVB = "platform/external/avb/+/8261ecd67956f6e9647ff5fd4aeb829f75fb3f66"
SOURCES = {
    "sm8150-v2.dtb": (CORAL, "421de5b539460b391c425133c5abb2e85a185ef92d1872c6d4fb0269e17c1de6"),
    "sm8150.dtb": (CORAL, "89b59123abefe32b5e70751bd5c23c9ddaaa15f3a29346cf7f50c79db72af48c"),
    "dtbo.img": (CORAL, "6700dd8c896ccbb031aa0c1db6fed02dd76b23cf9e43b47d0dc478a5cefe6ef5"),
    "mkbootimg.py": (MKBOOT, "37d84b3d162e0bc62e36c1f4e1c63c85ea0caa9f29be023eb2f8efe006ad948c"),
    "gki/generate_gki_certificate.py": (
        MKBOOT,
        "6ee0b2e3c3323ae8fccf326bf9a526451eac977005efabf7d129b3063bcfb945",
    ),
    "avbtool.py": (AVB, "69783733ce5e198317b02a5567cc356e898c891de872f58a963e9d5c082973c6"),
}


def require(condition, message):
    if not condition:
        raise ValueError(message)


def sha(data):
    return hashlib.sha256(data).hexdigest()


def verify(fetch=False):
    for name, (source, expected) in SOURCES.items():
        path = GOOGLE / name
        if fetch and not path.exists():
            url = f"https://android.googlesource.com/{source}/{name}?format=TEXT"
            with urllib.request.urlopen(url, timeout=90) as stream:
                data = base64.b64decode(stream.read())
            require(sha(data) == expected, f"download checksum mismatch: {name}")
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
        require(sha(path.read_bytes()) == expected, f"input changed: {name}")
    if fetch and not DTC.exists():
        DTC.parent.mkdir(parents=True, exist_ok=True)
        subprocess.run(
            [
                "git",
                "clone",
                "-q",
                "--branch",
                "v1.7.2",
                "--depth=1",
                "https://github.com/dgibson/dtc.git",
                DTC,
            ],
            check=True,
        )
    git = ["git", "-C", DTC]
    require(
        subprocess.check_output(git + ["rev-parse", "HEAD"], text=True).strip() == DTC_SHA,
        "unexpected libfdt revision",
    )
    require(
        not subprocess.check_output(git + ["status", "--porcelain", "--", "libfdt"]),
        "use a clean libfdt tree",
    )


def overlay(table, index):
    require(len(table) >= 32, "short DT table")
    magic, total, head, entry, count, start, page, version = struct.unpack_from(">8I", table)
    require(
        magic == 0xD7B7AB1E and head == 32 and entry == 32 and page == 4096 and version == 0,
        "unsupported DT table",
    )
    require(
        0 <= index < count and head <= start and start + count * entry <= total <= len(table),
        "DT table outside image",
    )
    size, offset = struct.unpack_from(">II", table, start + index * entry)
    require(
        offset >= start + count * entry and size >= 40 and offset + size <= total,
        "DT overlay outside table",
    )
    require(struct.unpack_from(">II", table, offset) == (0xD00DFEED, size), "invalid DT overlay")
    return table[offset : offset + size]


def prop(path, node, key, kind="x"):
    return subprocess.check_output(["fdtget", "-t", kind, path, node, key], text=True).strip()


def compose():
    table = (GOOGLE / "dtbo.img").read_bytes()
    base = GOOGLE / "sm8150-v2.dtb"
    for index, name, board in [(10, "coral", "51e05 0"), (11, "flame", "61e05 0")]:
        dtbo = GOOGLE / f"overlay-{index}.dtbo"
        dtbo.write_bytes(overlay(table, index))
        require(prop(dtbo, "/", "qcom,board-id") == board, "unexpected board ID")
        dest = GOOGLE / f"{name}{index}.dtb"
        subprocess.run(["fdtoverlay", "-i", base, "-o", dest, dtbo], check=True)
        require(
            prop(dest, "/soc/qcom,msm-pcm-routing", "qcom,msm-pcm-config", "s") == name,
            f"wrong board in overlay {index}",
        )
        print(
            f"{name} overlay {index} ({board}), splash",
            prop(dest, "/reserved-memory/cont_splash_region", "reg"),
        )
    # Google's base DTBs do not contain live RAM banks. These fixtures stand in for ABL in QEMU.
    # Two banks were observed on a different Coral. Never use them to authorize a phone boot.
    for name in ("coral10", "flame11"):
        blob = (GOOGLE / f"{name}.dtb").read_bytes()
        fixture = GOOGLE / f"{name}-fixture.dtb"
        fixture.write_bytes(blob)
        subprocess.run(
            [
                "fdtput",
                "-tx",
                fixture,
                "/memory",
                "reg",
                "0",
                "80000000",
                "0",
                "3cc00000",
                "0",
                "c0000000",
                "1",
                "40000000",
            ],
            check=True,
        )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--offline", action="store_true")
    args = parser.parse_args()
    os.umask(0o077)
    verify(not args.offline)
    compose()
    print("Inputs verified. Simulation trees stay outside the checkout.")


if __name__ == "__main__":
    main()
