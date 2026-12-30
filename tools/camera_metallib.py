#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""camera_metallib.py LIBRARY.metallib HEADER: the compiled shaders as bytes for user/camera_gpu.m."""
from pathlib import Path
import sys

data = Path(sys.argv[1]).read_bytes()
if data[:4] != b"MTLB":
    raise SystemExit("Not a Metal library")
Path(sys.argv[2]).write_text("// Made by tools/camera_metallib.py\n#pragma once\n#include <stddef.h>\n"
                             f"static const unsigned char camera_metallib[]={{{','.join(map(str, data))}}};\n"
                             "static const size_t camera_metallib_len=sizeof(camera_metallib);\n")
