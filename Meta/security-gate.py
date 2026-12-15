#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# The security tests a release must pass before sign_releases.py adds it to the feed: the sandboxes, the phishing
# protection with new profiles, outdated lists and a missing online check, the banking window, Clear-Site-Data and the
# cookies of responses. Run it in the build directory of the release, on Linux and on Windows. It writes a record of the
# version and the platform, which sign_releases.py asks for. It first makes sure every object the browser loads carries
# the shadow stack property, on Windows the /CETCOMPAT flag.

import argparse
import datetime
import json
import os
import platform
import subprocess
import sys

import shadow_stack_check

from pathlib import Path

# NB: The unit tests run as suites of their library: TestLibHTTP has TestClearSiteData, TestRequestServer has
#     TestCookieResponses and TestResourceMapSandbox, TestLibWebView has TestSafeBrowsing and TestBankingSites, and
#     TestLibCore checks how processes are spawned.
COMMON_TESTS = [
    "TestLibCore",
    "TestLibHTTP",
    "TestRequestServer",
    "TestLibWebView",
]
# NB: WebDriver does not run on Windows yet, so the tests that drive the browser run on Linux, where they also check the
#     namespaces and seccomp, as TestLibSandbox checks seccomp and Landlock; Windows has TestWindowsSandbox, which
#     checks its process limits from outside.
LINUX_TESTS = [
    "TestLibSandbox",
    "test-webdriver-phishing-protection",
    "test-webdriver-banking",
    "test-webdriver-security-gate",
]
WINDOWS_TESTS = ["TestWindowsSandbox"]


def record_directory():
    if platform.system() == "Windows":
        base = Path(os.environ.get("LOCALAPPDATA", Path.home() / "AppData" / "Local"))
    else:
        base = Path(os.environ.get("XDG_DATA_HOME", Path.home() / ".local" / "share"))
    return base / "dumango" / "security-gate"


def record_path(version, system):
    return record_directory() / f"{version}-{system.lower()}.json"


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--build-dir", required=True, help="The build directory of the release")
    parser.add_argument("--version", required=True, help="The version of the release")
    arguments = parser.parse_args()

    system = platform.system()
    if system == "Linux" and platform.machine() == "x86_64":
        unmarked = shadow_stack_check.unmarked_objects(arguments.build_dir)
        if unmarked:
            sys.exit("Security gate: these objects lack the shadow stack property, which turns shadow stacks off:\n  " + "\n  ".join(unmarked))
    if system == "Windows":
        unmarked = shadow_stack_check.windows_unmarked_images(arguments.build_dir)
        if unmarked:
            sys.exit("Security gate: these images are not linked with /CETCOMPAT:\n  " + "\n  ".join(unmarked))
    tests = COMMON_TESTS + {"Linux": LINUX_TESTS, "Windows": WINDOWS_TESTS}.get(system, [])
    listed = subprocess.run(["ctest", "--test-dir", arguments.build_dir, "-N"], capture_output=True, text=True, check=True).stdout
    names = {line.split(":", 1)[1].strip() for line in listed.splitlines() if line.strip().startswith("Test") and "#" in line}
    found = [test for test in tests if any(name == test or name.startswith(test + ".") or name.endswith("/" + test) for name in names)]
    missing = [test for test in tests if test not in found]
    # A test that the build does not have is a failure: a gate that skips what it cannot find lets everything through.
    if missing:
        sys.exit(f"Security gate: the build has no test {', '.join(missing)}")

    pattern = "^(" + "|".join(name.replace(".", "\\.") for name in sorted(names) if any(name == t or name.startswith(t + ".") or name.endswith("/" + t) for t in tests)) + ")$"
    result = subprocess.run(["ctest", "--test-dir", arguments.build_dir, "-R", pattern, "--output-on-failure", "--timeout", "300"])
    if result.returncode != 0:
        sys.exit("Security gate: failed")

    record = record_path(arguments.version, system)
    record.parent.mkdir(parents=True, exist_ok=True)
    record.write_text(json.dumps({
        "version": arguments.version,
        "platform": system,
        "tests": found,
        "passed": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
    }, indent=2) + "\n")
    print(f"Security gate passed for {arguments.version} on {system}: {record}")


if __name__ == "__main__":
    main()
