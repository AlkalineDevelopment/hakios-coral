#!/usr/bin/env python3
"""Check an existing restore download. Read only public archive and manifest data."""

import argparse
import hashlib
import plistlib
import zipfile
from pathlib import Path

KNOWN = {
    "24B119": (
        "27.2",
        10977446442,
        "35cb92a648aa7ed8fa1c609f4f900bc6e51e339f4b7c2e3b66ecc39f5f23906a",
    ),
    "24B156": (
        "27.2.1",
        10977415204,
        "34ce338903b6364bfcd5d053d74f35dfd49a8024203c03c45f5510129a0b3bb4",
    ),
}


def inventory(file):
    size = file.stat().st_size
    for build, (version, n, expected) in KNOWN.items():
        if n == size:
            break
    else:
        raise ValueError("File size does not match either pinned download")
    with file.open("rb") as stream:
        if hashlib.file_digest(stream, "sha256").hexdigest() != expected:
            raise ValueError("Checksum mismatch")
        with zipfile.ZipFile(stream) as z:
            manifest = plistlib.loads(z.read("BuildManifest.plist"))
            if (
                manifest["SupportedProductTypes"],
                manifest["ProductBuildVersion"],
                manifest["ProductVersion"],
            ) != (["iPhone12,1"], build, version):
                raise ValueError("Mismatched product, version or build")
            print(f"iPhone12,1 {version} {build} verified, SHA-256 {expected}")
            for role in ("OS", "Cryptex1,SystemOS", "Cryptex1,AppOS", "RestoreRamDisk"):
                paths = {
                    b["Manifest"][role]["Info"]["Path"]
                    for b in manifest["BuildIdentities"]
                    if role in b["Manifest"]
                }
                if not paths:
                    raise ValueError(f"Missing {role}")
                for name in sorted(paths):
                    with z.open(name) as member:
                        kind = "AEA1" if member.read(4) == b"AEA1" else "other"
                    print(
                        f"  {role:<18} {name} {z.getinfo(name).file_size} bytes ({kind})"
                    )
    return build


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("files", type=Path, nargs="+")
    for archive in parser.parse_args().files:
        inventory(archive)
