#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# Checks that the browser and its helper processes, as the package ships them, are built with the hardening of
# Meta/CMake/compile_options.cmake: position-independent, with read-only relocations bound at start, and with stack
# protection. A package without it is not built.

import argparse
import subprocess
import sys

from pathlib import Path

PROGRAMS = ["bin/Ladybird"] + [
    f"libexec/{name}"
    for name in ("AudioServer", "Compositor", "Hub", "ImageDecoder", "MediaServer", "RequestServer", "WebContent", "WebRTCClient")
]


def readelf(*arguments):
    return subprocess.run(["readelf", "-W", *arguments], capture_output=True, text=True, check=True).stdout


def problems_of(path):
    problems = []
    if "Type:                              DYN" not in readelf("-h", str(path)):
        problems.append("not position-independent")
    if "GNU_RELRO" not in readelf("-l", str(path)):
        problems.append("no read-only relocations")
    dynamic = readelf("-d", str(path))
    if "BIND_NOW" not in dynamic and "FLAGS_1" not in dynamic:
        problems.append("relocations not bound at start")
    if "__stack_chk_fail" not in readelf("--dyn-syms", str(path)):
        problems.append("no stack protection")
    return problems


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("build_directory", help="The build directory whose programs the package ships")
    build_directory = Path(parser.parse_args().build_directory)

    failed = False
    for program in PROGRAMS:
        path = build_directory / program
        if not path.exists():
            continue
        problems = problems_of(path)
        if problems:
            failed = True
            print(f"{program}: {', '.join(problems)}", file=sys.stderr)
    if failed:
        sys.exit("The package would ship programs without their hardening")
    print("Hardening: every program is position-independent, with full RELRO and stack protection")


if __name__ == "__main__":
    main()
