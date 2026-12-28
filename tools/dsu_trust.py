#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Bind the DSU kernel to one stock job cache in the pinned 24B156 restore."""
import argparse
import hashlib
import os
from pathlib import Path
import plistlib
import struct
import subprocess
import zipfile

from ipsw_inventory import KNOWN

# StaticTrustCache IM4P, detached envelope and complete CodeDirectory.
# Cross-checked against the Cepheus port (see NOTICE.md).
TRUST = "a75bf360ed5e8d6e2d2e71cb4c0e2c6fc5ee4eba64bebcfd3ab41fa3e08f4ed8"
ENVELOPE = "4b9ec428338256941922838a9f15ca07fae2f1eefcd17492a51d70be436eaa1a"
DIRECTORY = "1a73fdd2460d44f7d388d52e229a2fd77a4b37bd9c0911e25d22cd516204cb99"


def verify(trust, manifest_digest, signature, cache):
    if (len(trust) != 90505 or hashlib.sha384(trust).digest() != manifest_digest
            or hashlib.sha256(trust).hexdigest() != TRUST):
        raise ValueError("Unexpected 24B156 static trust cache")
    # Pinned DER envelope, trust cache v2 and fixed 24-byte entries.
    if (trust[:25] != bytes.fromhex("30830161841604494d34501604747273741601310483016170")
            or struct.unpack_from("<I", trust, 25)[0] != 2
            or struct.unpack_from("<I", trust, 45)[0] != 3769):
        raise ValueError("Unexpected static cache format")
    if len(signature) != 20109 or hashlib.sha256(signature).hexdigest() != ENVELOPE:
        raise ValueError("Unexpected detached signature")
    cd = signature[44:44+20017]
    digest = hashlib.sha256(cd).digest()
    if digest.hex() != DIRECTORY or len(cache) != 2534100:
        raise ValueError("Unexpected CodeDirectory or job list")
    hits = [i for i in range(3769) if trust[49+24*i:49+24*(i+1)] == digest[:20] + b"\x02\x00\x02\x00"]
    if hits != [416]:
        raise ValueError("Static trust cache must include the original job list")
    if (struct.unpack_from(">II", cd) != (0xFADE0C02, len(cd))
            or struct.unpack_from(">I", cd, 16)[0] != 209
            or struct.unpack_from(">II", cd, 28) != (619, len(cache))
            or cd[36:40] != bytes((32, 2, 0, 12))):
        raise ValueError("Unexpected page layout")
    for i in range(619):
        page = cache[4096*i:4096*(i+1)]
        if hashlib.sha256(page).digest() != cd[209+32*i:209+32*(i+1)]:
            raise ValueError(f"Job list page {i} failed verification")


def load(root):
    version, size, expected = KNOWN["24B156"]
    archive = root / "iPhone12,1_27.2.1_24B156_Restore.ipsw"
    if (archive.is_symlink() or archive.stat().st_size != size
            or (root / "verified.sha256").read_text().split()[0] != expected):
        raise ValueError("Expected a verified 24B156 restore")
    with zipfile.ZipFile(archive) as z:
        m = plistlib.loads(z.read("BuildManifest.plist"))
        if m["ProductBuildVersion"] != "24B156" or m["ProductVersion"] != version:
            raise ValueError("Unsupported restore")
        entries = [x["Manifest"]["StaticTrustCache"] for x in m["BuildIdentities"]
                   if x["Info"]["DeviceClass"] == "n104ap"]
        if not entries or any(e.get("Trusted") is not True for e in entries):
            raise ValueError("No trusted N104AP static cache")
        (path, digest), = {(e["Info"]["Path"], e["Digest"]) for e in entries}
        trust = z.read(path)
    cache = root / "mounted/root/System/Library/xpc/launchd.plist"
    sig = cache.with_suffix(".plist.sig")
    subprocess.run(["/usr/bin/codesign", "--verify", "--strict", "--detached", sig, cache], check=True)
    return trust, digest, sig.read_bytes(), cache.read_bytes()


def generate(root, out):
    verify(*load(root))
    with out.open("x") as f:
        for name, value in (("envelope", ENVELOPE), ("directory", DIRECTORY)):
            data = ",".join("0x" + value[i:i+2] for i in range(0, 64, 2))
            f.write(f"static constexpr uint8_t {name}[32]={{{data}}};\n")
    print("24B156 static trust cache entry 416, detached signature and 619 job pages verified")


if __name__ == "__main__":
    os.umask(0o077)
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("header", type=Path)
    args = parser.parse_args()
    generate(args.root, args.header)
