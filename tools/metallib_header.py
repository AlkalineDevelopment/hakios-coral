#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""metallib_header.py LIBRARY.metallib HEADER NAME: compiled shaders as bytes for a program."""
from pathlib import Path
import sys

data, name = Path(sys.argv[1]).read_bytes(), sys.argv[3]
if data[:4] != b"MTLB" or not name.isidentifier():
    raise SystemExit("Not a Metal library, or not a name")
Path(sys.argv[2]).write_text("// Made by tools/metallib_header.py\n#pragma once\n#include <stddef.h>\n"
                             f"#define HM_{name.upper()} 1\n"
                             f"static const unsigned char {name}[] __attribute__((aligned(16)))={{{','.join(map(str, data))}}};\n"
                             f"static const size_t {name}_len=sizeof({name});\n")
