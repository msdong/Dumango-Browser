#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# glibc turns on hardware shadow stacks (Intel CET) in a process only if every object it loads carries the SHSTK
# property. A single unmarked library, such as one from a dependency tree built before the flags existed, silently turns
# them off in every process that loads it, as happened in 2026.48.206.

import re
import subprocess

from pathlib import Path


def vcpkg_library_directory(build_dir):
    cache = (Path(build_dir) / "CMakeCache.txt").read_text(errors="replace")
    installed = re.search(r"^VCPKG_INSTALLED_DIR:PATH=(.*)$", cache, re.M)
    triplet = re.search(r"^VCPKG_TARGET_TRIPLET:\w+=(.*)$", cache, re.M)
    if not installed or not triplet:
        return None
    return Path(installed.group(1)) / triplet.group(1) / "lib"


def is_elf(path):
    try:
        with open(path, "rb") as file:
            return file.read(4) == b"\x7fELF"
    except OSError:
        return False


def unmarked_objects(build_dir):
    build = Path(build_dir)
    candidates = [build / "bin" / "Ladybird", build / "bin" / "WebDriver"]
    candidates += sorted((build / "libexec").glob("*"))
    candidates += sorted((build / "lib64").glob("*.so*"))
    if vcpkg := vcpkg_library_directory(build_dir):
        candidates += sorted(vcpkg.glob("*.so*"))
    unmarked = []
    for path in candidates:
        if path.is_symlink() or not path.is_file() or not is_elf(path):
            continue
        notes = subprocess.run(["readelf", "-n", str(path)], capture_output=True, text=True).stdout
        if "SHSTK" not in notes:
            unmarked.append(str(path))
    return unmarked


# Windows enforces shadow stacks fully only inside images linked with /CETCOMPAT, which dumpbin shows as "CET compatible".
# NB: mimalloc ships mimalloc-redirect.dll only prebuilt and closed source, so it cannot be relinked. It only holds the
#     small stubs that send the C runtime's malloc to mimalloc; every other image must be marked.
PREBUILT_WINDOWS_IMAGES = {"mimalloc-redirect.dll"}


def windows_unmarked_images(build_dir):
    unmarked = []
    for path in sorted(Path(build_dir, "bin").glob("*")):
        if path.suffix.lower() not in (".exe", ".dll") or path.name.lower() in PREBUILT_WINDOWS_IMAGES:
            continue
        headers = subprocess.run(["dumpbin", "/headers", str(path)], capture_output=True, text=True).stdout
        if "CET compatible" not in headers:
            unmarked.append(str(path))
    return unmarked
