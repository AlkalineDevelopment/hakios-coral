#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Compile the shaders of the mounted restore for the Adreno 640 and list what is refused.

The libraries are read where they are. Apple's archives hold more libraries
inside a Mach-O file. Those are copied to the private work folder first.
"""
import argparse
import concurrent.futures
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess

FRAMEWORKS = "System/Library/Frameworks/"
PRIVATE = "System/Library/PrivateFrameworks/"
EXTENSIONS = "System/Library/ExtensionKit/Extensions/"
RENDERBOX = (PRIVATE + "RenderBox.framework/default.metallib",
             PRIVATE + "RenderBox.framework/archive.metallib")
# Which program asks for which library. A name appears under the first
# program that needs it. CoreAnimation is the only one that every frame uses.
CLIENTS = {
    "backboardd": (FRAMEWORKS + "QuartzCore.framework/default.metallib",),
    "MercuryPosterExtension": (EXTENSIONS + "MercuryPosterExtension.appex/Celosia.metallib",
                               EXTENSIONS + "MercuryPosterExtension.appex/Space.metallib",
                               EXTENSIONS + "MercuryPosterExtension.appex/default.metallib"),
    "PosterBoard": RENDERBOX + (EXTENSIONS + "GradientBackgroundPosterExtension.appex/default.metallib",
                                EXTENSIONS + "DynamicBackgroundPosterExtension.appex/default.metallib",
                                FRAMEWORKS + "ContactsUI.framework/PlugIns/MonogramPosterExtension.appex/default.metallib",
                                PRIVATE + "WatchFacesWallpaperSupport.framework/default.metallib"),
    "Setup": (PRIVATE + "SetupAssistantSupportUI.framework/default.metallib",
              PRIVATE + "SiriSetup.framework/default.metallib"),
    "SpringBoard": (PRIVATE + "SiriUICore.framework/default.metallib",
                    PRIVATE + "SiriUICore.framework/archive.metallib",
                    PRIVATE + "MediaCoreUI.framework/default.metallib",
                    PRIVATE + "IconRendering.framework/default.metallib",
                    PRIVATE + "IconRendering.framework/binary.metallib",
                    PRIVATE + "CoreMaterial3D.framework/default.metallib",
                    PRIVATE + "CoreUI.framework/default.metallib",
                    PRIVATE + "PhotosSwiftUICore.framework/default.metallib",
                    PRIVATE + "Portrait.framework/default.metallib",
                    PRIVATE + "VFX.framework/default.metallib",
                    FRAMEWORKS + "CoreImage.framework/default.metallib",
                    FRAMEWORKS + "CoreImage.framework/ci_ubershader.metallib"),
}
# The build stops if one of these is refused. Tile shaders are kernels, and
# this device says it has none.
REQUIRED = {"backboardd": ("vertex", "fragment")}
LINE = re.compile(r"sweep: (vertex|fragment|kernel) +(\S.*?) +(ok|REFUSED: .*)")


def carve(data):
    """Offsets and lengths of the libraries inside an archive for Apple's GPU."""
    if data[:4] != b"\xcf\xfa\xed\xfe":
        raise ValueError("Expected a Mach-O shader archive")
    found, at = [], 0
    while (at := data.find(b"MTLB", at)) >= 0:
        size = struct.unpack_from("<Q", data, at + 16)[0] if at + 0x58 <= len(data) else 0
        if 0x58 <= size <= len(data) - at:
            found.append((at, size))
            at += size
        else:
            at += 4
    return found


def pieces(path, work):
    """The library itself, or a private copy of each one inside the archive."""
    data = path.read_bytes()
    if data[:4] in (b"MTLB", b"\xca\xfe\xba\xbe"):
        return [path]
    result = []
    for number, (at, size) in enumerate(carve(data)):
        name = "-".join(path.parts[-2:]).replace(".metallib", f"-{number}.metallib")
        copy = work / name
        copy.write_bytes(data[at:at + size])
        result.append(copy)
    return result


def parse(text):
    if not re.search(r"^sweep: in all: ", text, re.M):
        raise ValueError("The compiler stopped before the end of the library")
    return [(kind, name, "" if state == "ok" else state[len("REFUSED: "):])
            for kind, name, state in LINE.findall(text)]


def sweep(tool, path, environment):
    run = subprocess.run([tool, "-v", "-p", path], env=environment, text=True,
                         stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, check=False)
    return parse(run.stdout)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path, help="mounted 24B156 System volume")
    parser.add_argument("tool", type=Path, help="sweep program built for the A640")
    parser.add_argument("work", type=Path, help="new private folder")
    parser.add_argument("--cache", type=Path, help="keep the compiled stages here")
    parser.add_argument("--jobs", type=int, default=6)
    parser.add_argument("--clients", default=",".join(CLIENTS))
    args = parser.parse_args()
    chosen = args.clients.split(",")
    if not set(chosen) <= set(CLIENTS):
        parser.error("Expected some of " + ",".join(CLIENTS))
    args.work.mkdir(mode=0o700)
    environment = {k: v for k, v in os.environ.items() if not k.startswith("HAKIOS_METAL_")}
    environment["HAKIOS_METAL_LISTING"] = "0"
    if args.cache:
        args.cache.mkdir(mode=0o755)
        environment["HAKIOS_METAL_CACHE"] = str(args.cache.resolve())
    jobs = [(client, library, piece) for client in chosen for library in CLIENTS[client]
            for piece in pieces(args.root / library, args.work)]
    with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
        results = list(pool.map(lambda j: sweep(args.tool, j[2], environment), jobs))
    report = {}
    for (client, library, _), rows in zip(jobs, results):
        row = report.setdefault(client, {}).setdefault(library, {})
        for kind, name, why in rows:
            total = row.setdefault(kind, {"functions": 0, "refused": {}})
            total["functions"] += 1
            if why:
                total["refused"].setdefault(name, why)
    failed = []
    for client, libraries in report.items():
        for library, kinds in libraries.items():
            short = "/".join(library.split("/")[-2:])
            print(client, short, ", ".join(
                f"{kind} {row['functions'] - len(row['refused'])} of {row['functions']}"
                for kind, row in sorted(kinds.items())) or "no pipeline function")
            for kind, row in kinds.items():
                if row["refused"] and kind in REQUIRED.get(client, ()):
                    failed.append(f"{short}: {sorted(row['refused'])}")
    (args.work / "report.json").write_text(json.dumps(report, indent=1, sort_keys=True) + "\n")
    for copy in args.work.glob("*.metallib"):
        copy.unlink()
    if args.cache:
        for left in args.cache.glob("*.tmp"):
            left.unlink()
        stages = list(args.cache.glob("*.stage"))
        print(f"{len(stages)} compiled stages, {sum(p.stat().st_size for p in stages)} bytes")
    if failed:
        shutil.rmtree(args.cache, ignore_errors=True) if args.cache else None
        raise SystemExit("A required shader was refused: " + "; ".join(failed))


if __name__ == "__main__":
    main()
