#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""One list of inserted libraries for the build, the first stage and its audit."""
import argparse
from collections import namedtuple
from pathlib import Path
import re

LIST = Path(__file__).resolve().parents[1] / "user/inject.list"
FOLDER = "/private/preboot/"
LIMIT = 4096  # kern.exec_inject in the HakiOS kernel, with the final NUL
APPS = "*.app"  # every app that no entry before names, see patches/0070
Entry = namedtuple("Entry", "library program profile initializers")


def parse(text):
    entries = []
    for line in text.splitlines():
        words = line.split("#", 1)[0].split()
        if not words:
            continue
        if len(words) < 4:
            raise ValueError("Expected a library, program, profile and initializer")
        entry = Entry(words[0], words[1], words[2], tuple(words[3:]))
        if (not re.fullmatch(r"libcoral-[a-z]{1,24}\.dylib", entry.library)
                or not (entry.program == APPS or re.fullmatch(r"[A-Za-z0-9_.-]{1,32}", entry.program))
                or entry.profile not in ("display", "lock")
                or any(not re.fullmatch(r"_[a-z_]{1,40}", x) for x in entry.initializers)):
            raise ValueError(f"Invalid insertion: {line.strip()}")
        entries.append(entry)
    # A program takes several libraries only through one joined variable. Link
    # code for the same program together, so each has one owner here.
    if (len({x.library for x in entries}) != len(entries)
            or len({x.program for x in entries}) != len(entries)):
        raise ValueError("A library or program is listed twice")
    if any(x.program == APPS for x in entries[:-1]):
        raise ValueError("The entry for all apps comes last")
    if not any(x.profile == "display" for x in entries):
        raise ValueError("Missing display component")
    return entries


def selected(lock, path=LIST):
    return [x for x in parse(path.read_text()) if lock or x.profile == "display"]


def profile(entries):
    """The exact string for kern.exec_inject. No leading or trailing separator."""
    value = ";".join(f"{FOLDER}{x.library} {x.program}" for x in entries)
    if not value or len(value) >= LIMIT:
        raise ValueError("Insertion profile does not fit")
    return value


def header(entries):
    return (f'#define CORAL_INJECT "{profile(entries)}"\n'
            f"#define CORAL_INJECT_COUNT {len(entries)}\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--lock", action="store_true", help="include the lock screen libraries")
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument("--header", type=Path, help="write the first stage's constants")
    group.add_argument("--libraries", action="store_true", help="print the library names in order")
    group.add_argument("--initializers", metavar="LIBRARY", help="print the expected initializers")
    args = parser.parse_args()
    chosen = selected(args.lock)
    if args.header:
        with args.header.open("x") as out:
            out.write(header(chosen))
    elif args.libraries:
        print("\n".join(x.library for x in chosen))
    else:
        found = [x for x in chosen if x.library == args.initializers]
        if not found:
            parser.error("library is not in this profile")
        print("\n".join(found[0].initializers))
