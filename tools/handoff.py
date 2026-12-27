#!/usr/bin/env python3
"""Exercise the unmodified ARM64 Image with a synthetic ABL handoff under QEMU TCG."""

import argparse
import json
import select
import shutil
import struct
import subprocess
import tempfile
import time
from pathlib import Path

from inputs import GOOGLE, LAB, require, sha

KERNEL = 0x80080000
TREE = 0x84500000
TRAMPOLINE = 0x78000000
FB = 0x9C400000
FRAME = 1440 * 3040 * 4
GUARD = 4096
ARENA = 0x100000000
ARENA_END = ARENA + 0x40000000


def symbol(image, name):
    lines = (image.parent / "symbols.txt").read_text().splitlines()
    return next(int(line.split()[0], 16) for line in lines if line.endswith(" " + name))


class Machine:
    def __init__(
        self, work, image, dtb, serial=None, pixel=False, ufs=False, xnu=False, cpus=1,
        resident=None, *, pause_on_reset=False, backing=None, reads=None,
    ):
        require(cpus in (1, 2, 4, 8), 'unsupported CPU count')
        self.work = work
        self.mib = symbol(image, "xnu_window_mib") if xnu else 1024
        self.arena_start = symbol(image, "xnu_window_base") if xnu else ARENA
        if xnu:
            require((self.arena_start, self.mib) == (0xC0000000, 5120), "invalid RAM window")
        self.arena_end = self.arena_start + (self.mib << 20)
        # MOVZ X0,#0x8450,LSL#16 / MOVZ X1,#0x8008,LSL#16 / BR X1
        (work / "entry").write_bytes(
            struct.pack(
                "<III",
                0xD2A00000 | (TREE >> 16) << 5,
                0xD2A00001 | (KERNEL >> 16) << 5,
                0xD61F0020,
            )
        )
        (work / "guard").write_bytes(b"\xa5" * GUARD)
        args = [
            "/lab/qemu-coral/qemu-system-aarch64" if pixel else "qemu-system-aarch64",
            "-M",
            "virt,gic-version=3",
            "-cpu",
            "cortex-a76,cntfrq=19200000" if pixel else "cortex-a76",
            "-smp",
            str(cpus),
            "-m",
            # virt RAM starts at 1 GiB, the real phone's first bank at 2 GiB.
            # Map up through the guard beyond the XNU window, even at 8 GiB PA.
            f"{max(6144, (self.arena_end >> 20) - 1024 + 256)}M",
            "-accel",
            "tcg",
            "-nodefaults",
            "-nic",
            "none",
            *(["-action", "reboot=shutdown,shutdown=pause"] if pause_on_reset else ["-no-reboot"]),
            "-display",
            "none",
            "-monitor",
            "none",
            "-qmp",
            "stdio",
            "-S",
        ]
        if serial:
            args.extend(["-serial", f"file:{serial}"])
        if ufs:
            require(pixel, "UFS fixture needs the local Coral machine")
            args[2] += ",highmem-ecam=off"
            (work / "entry").write_bytes(Path("ufs_entry").read_bytes())
            (work / "events").write_text(
                "ufs_*\nscsi_req_parsed*\nblk_co_preadv\nblk_co_pwritev\n"
            )
            args.extend(
                [
                    "-device",
                    "ufs,id=storage,bus=pcie.0,addr=01.0,serial=LAB",
                    "-drive",
                    f"if=none,id=fixture,readonly=on,format=raw,file={work}/fixture.raw",
                    "-device",
                    "ufs-lu,bus=storage,drive=fixture,lun=0",
                    "-trace",
                    f"events={work}/events,file={work}/trace",
                ]
            )
        extra = []
        if (backing is None) != (reads is None):
            raise ValueError("A VM backing file requires a separate read trace")
        if backing is not None:
            from trace_disk import check_backing
            require(resident is not None and xnu and cpus == 8 and serial and not pixel and not ufs,
                    "Read-through storage is exclusive to the eight-core serial VM")
            check_backing(backing, resident, image, serial, reads)
            (work / "events").write_text("virtio_blk_handle_read\nvirtio_blk_handle_write\n")
            args.extend([
                "-global", "virtio-mmio.force-legacy=false",
                "-drive", "if=none,id=system,format=raw,readonly=on,file=" +
                          str(backing.resolve()).replace(",", ",,"),
                "-device", "virtio-blk-device,drive=system",
                "-trace", f"events={work}/events,file={str(reads).replace(',', ',,')}",
            ])
        if resident is not None:
            from resident import ADDRESS, describe
            require(xnu and not ufs and cpus == 8, "resident disk requires eight-core XNU")
            require(image.read_bytes().count(describe(resident)) == 1,
                    "resident disk differs from the selected image")
            extra.append((ADDRESS, resident))
        for addr, path in [
            (KERNEL, image),
            (TREE, dtb),
            *extra,
            (FB - GUARD, work / "guard"),
            (FB + FRAME, work / "guard"),
            (self.arena_start, work / "guard"),
            (self.arena_start - GUARD, work / "guard"),
            (self.arena_end, work / "guard"),
            (TRAMPOLINE, work / "entry"),
        ]:
            args.extend(
                [
                    "-device",
                    f"loader,file={str(path).replace(',', ',,')},addr={addr},force-raw=on",
                ]
            )
        args.extend(["-device", f"loader,addr={TRAMPOLINE},cpu-num=0"])
        self.p = subprocess.Popen(
            args, stdin=subprocess.PIPE, stdout=subprocess.PIPE, bufsize=0
        )
        try:
            # QEMU loads the resident disk before completing negotiation.
            # Keep the shorter timeout for all guest checkpoints.
            self.response_timeout = 45 if resident is not None else 10
            require("QMP" in self.recv(), "missing QMP greeting")
            self.cmd("qmp_capabilities")
            self.response_timeout = 10
        except BaseException:
            self.close()
            raise

    def recv(self):
        require(select.select([self.p.stdout], [], [], self.response_timeout)[0],
                "QMP response timed out")
        line = self.p.stdout.readline()
        require(line, "QEMU stopped before its checkpoint")
        return json.loads(line)

    def cmd(self, command, **args):
        self.p.stdin.write(
            json.dumps({"execute": command, "arguments": args}).encode() + b"\n"
        )
        while True:
            message = self.recv()
            if "event" in message:
                continue
            require("return" in message, str(message))
            return message["return"]

    def read(self, address, n):
        out = self.work / "read"
        self.cmd("pmemsave", val=address, size=n, filename=str(out))
        data = out.read_bytes()
        require(len(data) == n, "short guest memory read")
        return data

    def registers(self):
        return self.cmd("human-monitor-command", **{"command-line": "info registers"})

    def close(self):
        if self.p.poll() is None:
            self.p.terminate()
            try:
                self.p.wait(timeout=4)
            except subprocess.TimeoutExpired:
                self.p.kill()
                self.p.wait()
        self.p.stdin.close()
        self.p.stdout.close()


def capture(frame, dest):
    # Encode QEMU's raw BGRA buffer as a PNG without rescaling it.
    subprocess.run(
        [
            "ffmpeg",
            "-v",
            "error",
            "-y",
            "-f",
            "rawvideo",
            "-pixel_format",
            "bgra",
            "-video_size",
            "1440x3040",
            "-i",
            "pipe:0",
            "-frames:v",
            "1",
            dest,
        ],
        input=frame,
        check=True,
    )


def probe(image, dtb, expect_marker):
    park = KERNEL + symbol(image, "stop") + 4
    with tempfile.TemporaryDirectory() as temp:
        m = Machine(Path(temp), image, dtb)
        try:
            m.cmd("cont")
            deadline = time.monotonic() + 12
            while time.monotonic() < deadline:
                time.sleep(0.15)
                if expect_marker:
                    if (
                        m.read(FB + (2935 * 1440 + 1000) * 4, 128).find(
                            bytes.fromhex("cbb99fff")
                        )
                        >= 0
                    ):
                        break
                elif f"PC={park:016x}" in m.registers():
                    break
            m.cmd("stop")
            regs = m.registers()
            frame = m.read(FB, FRAME)
            for address in (FB - GUARD, FB + FRAME, ARENA, ARENA - GUARD, ARENA_END):
                require(
                    m.read(address, GUARD) == b"\xa5" * GUARD,
                    f"guard changed at {address:#x}",
                )
            if expect_marker:
                mint = bytes.fromhex("b8e657ff")
                require(
                    frame[:4] == frame[-4:] == mint
                    and frame.count(mint) > 150000
                    and frame.count(bytes.fromhex("cbb99fff")) > 12000,
                    f"marker missing\n{regs[:600]}",
                )
                print("PASS: Coral marker and guards", sha(frame))
                if shutil.which("ffmpeg"):
                    capture(frame, LAB / "artifacts/probe/marker.png")
            else:
                require(not any(frame), "wrong board was drawn to")
                require(
                    f"PC={park:016x}" in regs, f"expected park loop, got {regs[:400]}"
                )
                print("PASS: Flame rejected, pristine viewport and guards")
            return frame
        finally:
            m.close()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--image", type=Path, default=LAB / "artifacts/probe/Image")
    args = parser.parse_args()
    probe(args.image, GOOGLE / "coral10-fixture.dtb", True)
    probe(args.image, GOOGLE / "flame11-fixture.dtb", False)
