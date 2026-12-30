#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Make the camera sensors' tables for the kernel out of this phone's own files.

The files are com.qti.sensormodule.metric_imx363, 481 and 520.bin of the vendor
partition. They and what this makes of them are Google's, Qualcomm's and Sony's
and belong in the private lab. Without an output it only lists what it found.

The format: at 0xa8, 0xb0 and 0xc0 the table of names, its size and the data's
start. A name is 72 bytes: number, name[32], ..., offset, size. All values are
64 bits wide. The first name is the driver's record. A register setting is 80
bytes: a slave (count, number), the address, the value (count, number), the bytes
of both, the operation, a wait (count, number)."""
import argparse
import hashlib
from pathlib import Path
import struct

# Number, SHA-256 of the file in TP1A.221005.002.B2, 7-bit address from the factory device tree's sensor.
SENSORS = (
    ("imx363", 0x363, 0x10, "c03965b29977a5ead5901bfe2b638b064ff725b49019346939bf2abb9c661937"),
    ("imx481", 0x481, 0x1A, "f47e689024c62d13d46bd7fbcebd165ba31f493e11470b227f36322bb3bf1b1a"),
    ("imx520", 0x520, 0x10, "ef0d9325306855649babcc23773edfe5809609d8c90262232980bcb448d5c8ba"),
)
# cam_sensor's numbers of what a step of the power sequence switches.
KINDS = {0: "MCLK", 1: "VANA", 2: "VDIG", 3: "VIO", 4: "VAF", 6: "CUSTOM1", 7: "CUSTOM2", 8: "RESET", 12: "CUSTOM3", 13: "CUSTOM4"}


class Module:
    def __init__(self, data):
        if data[:20] != b"QTI Chromatix Header" or b"Parameter Parser V1.3" not in data[:0x60]:
            raise ValueError("Not a sensor module file of the known kind")
        table, size, base = (struct.unpack_from("<Q", data, at)[0] for at in (0xA8, 0xB0, 0xC0))
        if table + size > len(data) or base > len(data) or size % 72 or not size:
            raise ValueError("The table of names is out of place")
        self.names, self.value = [], {}
        for at in range(table, table + size, 72):
            number, name = struct.unpack_from("<Q32s", data, at)
            offset, count = struct.unpack_from("<2Q", data, at + 56)
            if base + offset + count > len(data) or number in self.value:
                raise ValueError(f"Name {number} is out of place")
            self.names.append((number, name.split(b"\0")[0].decode("latin1")))
            self.value[number] = data[base + offset:base + offset + count]

    def words(self, number):
        value = self.value[number]
        return struct.unpack(f"<{len(value) // 8}Q", value)

    def first(self, name):
        return next(number for number, found in self.names if found == name)

    def writes(self, number):
        """(address, value, bytes of the address, bytes of the value, microseconds to wait after)"""
        words, found = self.words(number), []
        if len(words) % 10:
            raise ValueError("A register setting of an unknown size")
        for at in range(0, len(words), 10):
            slaves, _, address, count, values, wide, bytes_, operation, waits, wait = words[at:at + 10]
            if slaves or operation or wide != 2 or bytes_ not in (1, 2) or address > 0xFFFF or not count:
                raise ValueError(f"A register setting of an unknown kind at {address:#x}")
            pause = self.words(wait)[0] if waits else 0
            for value in self.words(values)[:count]:
                if value >> 8 * bytes_ or pause > 1000000:
                    raise ValueError(f"An unlikely value at {address:#x}")
                found.append((address, value, wide, bytes_, pause))
        return found


def sensor(data, number, address):
    module = Module(data)
    driver = module.words(module.names[0][0])
    # Slave address in eight bits, bytes of address and value, where the id is, the id, its mask.
    if module.names[0][1] != "sensorDriverData" or driver[5] != address << 1 or driver[7:9] != (2, 2) or driver[10] != number:
        raise ValueError("Not this sensor")
    power = []
    for count, at in ((driver[13], driver[14]), (driver[15], driver[16])):
        words = module.words(at)
        steps = [words[i:i + 3] for i in range(0, 3 * count, 3)]
        if not 0 < count <= 12 or any(len(s) != 3 or s[0] not in KINDS or s[2] > 100 for s in steps):
            raise ValueError("A power sequence of an unknown kind")
        power.append([(kind, value, ms) for kind, value, ms in steps])
    if any(value != 24000000 for kind, value, _ in power[0] if kind == 0) or {k for k, _, _ in power[0]} != {k for k, _, _ in power[1]}:
        raise ValueError("The power sequences do not match")
    info = module.words(module.first("resolutionInfo"))
    raw, modes, own = module.value[info[3]], [], set()
    if not 0 < info[2] <= 16 or len(raw) != 280 * info[2]:
        raise ValueError("Resolutions of an unknown size")
    for i in range(info[2]):
        f = struct.unpack_from("<35Q", raw, 280 * i)
        stream = module.words(f[2])
        fps, = struct.unpack_from("<d", raw, 280 * i + 96)
        width, height = stream[4], stream[5]
        if stream[1] != 0x2B or stream[6] != 10 or not 0 < width <= 8192 or not 0 < height <= 8192 or not 1 < fps < 500 or f[13] not in (2, 4) or f[17]:
            raise ValueError(f"Mode {i} is not RAW10 over a D-PHY")
        writes = module.writes(f[21])
        if len(writes) < f[20]:
            raise ValueError(f"Mode {i} has too few settings")
        own.add(f[21])
        modes.append({"width": width, "height": height, "lanes": f[13], "settle": f[16], "clock": f[8], "line": f[3], "frame": f[4],
                      "fps": fps, "cfa": f[0], "writes": writes})
    # The lists beside the modes come in the order of the file, after these names.
    roles = {"regToRealGain": ["on", "off", "hold", "release"], "initSettings": ["init"]}
    lists, after = {}, ""
    for number_, name in module.names:
        if name in roles:
            after = name
        elif name in ("masterSettings", "slaveSettings", "testPatternData", "iHDRSettings"):
            after = ""
        elif name == "regSetting" and number_ not in own and after:
            for role in roles[after]:
                if role not in lists:
                    lists[role] = module.writes(number_)
                    break
    stream = {role: [w[1] for w in lists.get(role, ()) if w[0] == 0x0100] for role in ("on", "off")}
    if stream != {"on": [1], "off": [0]} or "init" not in lists:
        raise ValueError("The lists for the start and the stop are not where they should be")
    return {"id_at": driver[9], "id": number, "address": address, "up": power[0], "down": power[1], "modes": modes, "lists": lists}


def header(found):
    out = ["// Generated by tools/camera_sensors.py. Private: this phone's sensor settings.", "#pragma once"]
    for name, s in found:
        for role, writes in [(r, s["lists"][r]) for r in ("init", "on", "off", "hold", "release") if r in s["lists"]] + \
                [(f"mode{i}", m["writes"]) for i, m in enumerate(s["modes"])]:
            rows = "".join(f"{{{a:#x},{v:#x},{n},{us}}}," for a, v, _, n, us in writes)
            out.append(f"static const struct coral_cam_write {name}_{role}[]={{{rows}}};")
        rows = "".join("{%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%s_mode%d}," % (
            m["width"], m["height"], m["lanes"], m["settle"], m["clock"], m["line"], m["frame"], round(m["fps"] * 1000), m["cfa"],
            len(m["writes"]), name, i) for i, m in enumerate(s["modes"]))
        out.append(f"static const struct coral_cam_mode {name}_modes[]={{{rows}}};")
    out.append("static const struct coral_cam_table coral_cam_tables[]={")
    for name, s in found:
        steps = ["{" + "".join(f"{{{kind},{int(bool(value))},{ms}}}," for kind, value, ms in s[way]) + "}" for way in ("up", "down")]
        refs = ",".join(f"{name}_{r},{len(s['lists'][r])}" for r in ("init", "on", "off"))
        out.append(f'    {{"{name}",{s["address"]:#x},{s["id_at"]:#x},{s["id"]:#x},{len(s["up"])},{len(s["down"])},{steps[0]},{steps[1]},'
                   f'{name}_modes,{len(s["modes"])},{refs}}},')
    return "\n".join(out + ["};", ""])


def load(folder):
    found = []
    for name, number, address, digest in SENSORS:
        data = (folder / f"com.qti.sensormodule.metric_{name}.bin").read_bytes()
        if hashlib.sha256(data).hexdigest() != digest:
            raise ValueError(f"{name}: not the file of the build on the phone")
        found.append((name, sensor(data, number, address)))
    return found


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("header", type=Path, nargs="?")
    args = parser.parse_args()
    sensors = load(args.folder)
    if args.header:
        args.header.write_text(header(sensors))
    for name, s in sensors:
        print(name, " ".join(f"{KINDS[k]}={v}+{ms}" for k, v, ms in s["up"]))
        for i, m in enumerate(s["modes"]):
            print(f"  {i}: {m['width']}x{m['height']} at {m['fps']:.1f}, {m['lanes']} lanes, {len(m['writes'])} writes")
        print("  " + ", ".join(f"{role} {len(writes)}" for role, writes in s["lists"].items()))
