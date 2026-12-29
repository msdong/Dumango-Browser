#!/usr/bin/env python3
# Records the profile for a profile-guided build (LADYBIRD_PGO, see Meta/CMake/compile_options.cmake).
#
#   cmake ... -DLADYBIRD_PGO=GENERATE -DLADYBIRD_PGO_DIR=<profile folder> -DLADYBIRD_ALLOW_SANDBOX_DISABLE=ON -B Build-pgo
#   ninja -C Build-pgo
#   Meta/pgo-train.py --build-dir Build-pgo --profile-dir <profile folder>
#   cmake ... -DLADYBIRD_PGO=USE -DLADYBIRD_PGO_DIR=<profile folder> -DLADYBIRD_ENABLE_LTO=ON -B Build && ninja -C Build
#
# The instrumented browser runs Speedometer 3.1, JetStream 3 and MotionMark 1.3.1 once each (through
# Meta/browser-benchmarks.py, in its own Xvfb display and with a fresh profile), which covers JavaScript, WebAssembly,
# DOM, style, layout, painting and canvas the way typical pages use them. The helper processes run without sandbox
# during the recording only, because the sandbox does not let them write their profile; only the instrumented build,
# which is never shipped, contains the switch for that (LADYBIRD_ALLOW_SANDBOX_DISABLE). GCC writes one .gcda file
# per object file, Clang .profraw files that are merged here into the default.profdata that the USE build reads.
#
# The Rust code writes .profraw files into the folder "rust", whatever the C++ compiler is; they become rust.profdata.
# Merging them takes an llvm-profdata of the LLVM version of rustc: the one of `rustup component add llvm-tools`, one in
# the PATH, or the one named with --llvm-profdata.
# Both builds need the same LADYBIRD_GENERATE_SYMBOL_FILES, as rustc's names for functions depend on the settings.

import argparse
import shutil
import subprocess
import sys
import tempfile
import uuid
from pathlib import Path


def find_llvm_profdata(named):
    if named:
        return shutil.which(named)
    libdir = subprocess.run(["rustc", "--print", "target-libdir"], capture_output=True, text=True).stdout.strip()
    bundled = shutil.which("llvm-profdata", path=str(Path(libdir).parent / "bin")) if libdir else None
    return bundled or shutil.which("llvm-profdata")


def merge_profraw(llvm_profdata, profraw, output):
    # NB: The files are named in a list, as there can be more of them than a command line holds.
    with tempfile.NamedTemporaryFile("w", suffix=".txt", encoding="utf-8", delete=False) as names:
        names.write("".join(f"{path}\n" for path in profraw))
    try:
        subprocess.run([llvm_profdata, "merge", "-output", str(output), "-f", names.name], check=True)
    finally:
        Path(names.name).unlink()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--build-dir", required=True, help="Build folder of the instrumented (LADYBIRD_PGO=GENERATE) build")
    parser.add_argument("--profile-dir", required=True, help="The LADYBIRD_PGO_DIR of that build")
    parser.add_argument("--suites", default="speedometer,jetstream,motionmark")
    parser.add_argument("--runs", type=int, default=1)
    parser.add_argument("--keep", action="store_true", help="Add to the profile already recorded instead of starting anew")
    parser.add_argument("--llvm-profdata", help="The llvm-profdata that merges the profiles of Rust and Clang code")
    args = parser.parse_args()

    build = Path(args.build_dir).resolve()
    profile = Path(args.profile_dir).resolve()
    webdriver = build / "bin" / "WebDriver"
    if not webdriver.exists():
        sys.exit(f"{webdriver} does not exist; build the instrumented browser first")
    llvm_profdata = find_llvm_profdata(args.llvm_profdata)
    if not llvm_profdata:
        sys.exit("llvm-profdata is needed to merge the profile of the Rust code: rustup component add llvm-tools")

    if not args.keep and profile.exists():
        for entry in profile.rglob("*"):
            if entry.is_file() and entry.suffix in (".gcda", ".profraw", ".profdata"):
                entry.unlink()
    profile.mkdir(parents=True, exist_ok=True)

    output = Path(tempfile.mkdtemp(prefix="pgo-training-"))
    try:
        result = subprocess.run([sys.executable, str(Path(__file__).with_name("browser-benchmarks.py")),
                                 "--browsers", "dumango", "--suites", args.suites, "--runs", str(args.runs),
                                 "--label", "pgo-training", "--output", str(output),
                                 "--dumango-webdriver", str(webdriver),
                                 "--dumango-disable-sandbox", "--dumango-exit-wait", "120"])
    finally:
        shutil.rmtree(output, ignore_errors=True)
    if result.returncode != 0:
        sys.exit("The training runs failed")

    gcda = list(profile.rglob("*.gcda"))
    rust_profraw = list((profile / "rust").glob("*.profraw"))
    clang_profraw = [path for path in profile.rglob("*.profraw") if path not in rust_profraw]
    if rust_profraw:
        merge_profraw(llvm_profdata, rust_profraw, profile / "rust.profdata")
    if clang_profraw:
        merge_profraw(llvm_profdata, clang_profraw, profile / "default.profdata")
    if not gcda and not rust_profraw and not clang_profraw:
        sys.exit("No profile was recorded; is the build instrumented (LADYBIRD_PGO=GENERATE)?")
    # The build tool does not see that a .gcda file changed. This name does, so that the USE build compiles everything anew.
    (profile / "recording-id").write_text(f"{uuid.uuid4().hex}\n")
    print(f"Profile recorded in {profile}: {len(gcda)} .gcda files, {len(rust_profraw)} .profraw files of "
          f"Rust and {len(clang_profraw)} of Clang code")


if __name__ == "__main__":
    main()
