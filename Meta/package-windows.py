#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause
#
# Builds the Windows installer of Dumango Browser from a release build:
#
#     python Meta/package-windows.py --build Build/release --version 2026.48.174 --output dumango-browser-2026.48.174-win64.exe
#
# It installs the browser's runtime files into a fresh folder, adds what Windows does not have (the Qt plugins and the C++
# runtime of the compiler), marks the folder as installed by the installer, so that the browser updates itself through it,
# checks that every program in it finds all the libraries it loads, and runs makensis on Meta/CMake/windows.

import argparse
import glob
import os
import re
import shutil
import subprocess
import sys

from pathlib import Path

SOURCE_DIRECTORY = Path(__file__).resolve().parent.parent

# The libraries that every Windows has, which no program needs to bring along.
SYSTEM_LIBRARY = re.compile(
    r"^(api-ms-win-.*|ext-ms-.*|kernel32|kernelbase|user32|gdi32|gdiplus|advapi32|shell32|shlwapi|ole32|oleaut32|"
    r"comdlg32|comctl32|ws2_32|bcrypt|bcryptprimitives|crypt32|ncrypt|secur32|sspicli|userenv|version|winmm|imm32|"
    r"setupapi|cfgmgr32|dwmapi|uxtheme|dwrite|d2d1|d3d9|d3d11|d3d12|dxgi|dcomp|dxva2|mf|mfplat|mfreadwrite|"
    r"mfuuid|wtsapi32|netapi32|iphlpapi|dnsapi|winhttp|wininet|normaliz|rpcrt4|ntdll|psapi|powrprof|propsys|"
    r"authz|wldap32|msimg32|opengl32|glu32|hid|dbghelp|ucrtbase|mpr|shcore|winspool\.drv|wintrust|"
    r"credui|cryptui|mswsock|avrt|ksuser|mmdevapi|synchronization|uiautomationcore|wevtapi|dxcore|"
    r"windowscodecs|urlmon|msvcrt|combase|d3dcompiler_47|usp10|wbemuuid|fwpuclnt|ntdsapi|webauthn|fontsub|wtsapi32|dbgeng|dxguid|ninput|oleacc|winusb)\.dll$",
    re.IGNORECASE,
)


def run(command, **kwargs):
    print("+", " ".join(str(part) for part in command), flush=True)
    subprocess.run([str(part) for part in command], check=True, **kwargs)


def find_tool(name, candidates):
    found = shutil.which(name)
    if found:
        return Path(found)
    for pattern in candidates:
        for match in sorted(glob.glob(pattern), reverse=True):
            return Path(match)
    sys.exit(f"{name} is missing")


def copy_missing_libraries(build, stage):
    # The build copies every library a program needs next to it; the installation takes only the programs' own.
    for folder in ("bin",):
        built = build / folder
        if not built.is_dir():
            continue
        (stage / folder).mkdir(parents=True, exist_ok=True)
        for library in built.glob("*.dll"):
            target = stage / folder / library.name
            if not target.exists():
                shutil.copy2(library, target)


def copy_compiler_runtime(stage):
    vc_tools = os.environ.get("VCToolsRedistDir")
    patterns = []
    if vc_tools:
        patterns.append(os.path.join(vc_tools, "x64", "Microsoft.VC14*.CRT", "*.dll"))
    patterns.append(r"C:\Program Files*\Microsoft Visual Studio\*\*\VC\Redist\MSVC\*\x64\Microsoft.VC14*.CRT\*.dll")
    for pattern in patterns:
        libraries = glob.glob(pattern)
        if libraries:
            for folder in ("bin", "libexec"):
                if (stage / folder).is_dir():
                    for library in libraries:
                        shutil.copy2(library, stage / folder / os.path.basename(library))
            return
    sys.exit("The C++ runtime of the compiler is missing")


def imports_of(readobj, program):
    output = subprocess.run([str(readobj), "--coff-imports", str(program)], check=True, capture_output=True, text=True)
    return re.findall(r"Name: (\S+\.dll)", output.stdout, re.IGNORECASE)


def check_libraries(readobj, stage):
    missing = []
    for program in list(stage.rglob("*.exe")) + list(stage.rglob("*.dll")):
        if program.name.lower() == "deinstallieren.exe":
            continue
        for library in imports_of(readobj, program):
            if SYSTEM_LIBRARY.match(library):
                continue
            # Qt plugins load the Qt libraries from bin.
            if not (program.parent / library).exists() and not (stage / "bin" / library).exists():
                missing.append(f"{program.relative_to(stage)}: {library}")
    if missing:
        sys.exit("Libraries are missing:\n  " + "\n  ".join(sorted(set(missing))))


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--build", type=Path, required=True)
    parser.add_argument("--version", required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--stage", type=Path)
    # A command that signs one file in place, with {file} for its path, such as
    # 'signtool sign /fd sha256 /tr http://timestamp.example /td sha256 /a "{file}"'. Without it nothing is signed.
    parser.add_argument("--sign-command")
    arguments = parser.parse_args()
    if arguments.sign_command and "{file}" not in arguments.sign_command:
        sys.exit("The sign command must name the file as {file}")

    if not re.fullmatch(r"[0-9]+\.[0-9]+\.[0-9]+", arguments.version):
        sys.exit("The version must look like 2026.48.174")

    build = arguments.build.resolve()
    stage = (arguments.stage or build / "windows-package").resolve()
    output = arguments.output.resolve()
    if stage.exists():
        shutil.rmtree(stage)

    run(["cmake", "--install", build, "--prefix", stage, "--component", "dumango_Runtime"])
    copy_missing_libraries(build, stage)
    # On Windows the browser starts its helper processes from its own folder, where Windows also finds their libraries.
    libexec = stage / "libexec"
    if libexec.is_dir():
        for program in libexec.glob("*.exe"):
            shutil.move(program, stage / "bin" / program.name)
        shutil.rmtree(libexec)
    # The import libraries are only for building against the browser's libraries.
    shutil.rmtree(stage / "lib", ignore_errors=True)

    windeployqt = find_tool("windeployqt", [str(build / "vcpkg_installed" / "*" / "tools" / "Qt6" / "bin" / "windeployqt.exe")])
    run([windeployqt, "--release", "--no-translations", "--no-compiler-runtime", "--no-system-d3d-compiler",
         "--no-system-dxc-compiler", "--no-opengl-sw", "--no-quick-import", "--dir", stage / "bin", stage / "bin" / "ladybird.exe"])
    copy_compiler_runtime(stage)

    resources = stage / "share" / "Lagom"
    resources.mkdir(parents=True, exist_ok=True)
    (resources / "package-format").write_text("NSIS\n", encoding="ascii")

    readobj = find_tool("llvm-readobj", [r"C:\Program Files\LLVM\bin\llvm-readobj.exe"])
    check_libraries(readobj, stage)

    # Only the browser's own programs are signed; the libraries of other projects (Qt, vcpkg, the compiler's runtime)
    # keep the signature their makers gave them, or none.
    sign_defines = []
    if arguments.sign_command:
        for program in sorted((stage / "bin").glob("*.exe")):
            # NB: The command is not printed, as it may hold a token of the signing service.
            print(f"+ signing {program.name}", flush=True)
            subprocess.run(arguments.sign_command.replace("{file}", str(program)), shell=True, check=True)
        # makensis signs the uninstaller it writes into the installer and then the installer itself, with %1 for the file.
        sign_defines = [f"/DSIGN_COMMAND={arguments.sign_command.replace('{file}', '%1')}"]

    makensis = find_tool("makensis", [r"C:\Program Files*\NSIS\makensis.exe"])
    output.parent.mkdir(parents=True, exist_ok=True)
    run([makensis, "/V2", "/INPUTCHARSET", "UTF8", f"/DVERSION={arguments.version}", f"/DSTAGE={stage}",
         f"/DOUTFILE={output}", *sign_defines, SOURCE_DIRECTORY / "Meta" / "CMake" / "windows" / "dumango-installer.nsi"])
    print(f"{output} ({output.stat().st_size // (1024 * 1024)} MiB)")


if __name__ == "__main__":
    main()
