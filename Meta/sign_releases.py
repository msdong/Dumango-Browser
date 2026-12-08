#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# Signs Meta/releases.json for the browser's update check: it raises the feed's serial, which the browser never lets go
# back, sets when the feed expires, and writes the Ed25519 signature of the file as it is to Meta/releases.json.sig.
# The private key stays on the maintainer's machine and never goes into the repository.

import argparse
import base64
import datetime
import hashlib
import json
import os
import re
import subprocess
import tempfile

from pathlib import Path

FEED = Path(__file__).resolve().parent / "releases.json"
REPOSITORY_URL = "https://git.dumango.com/msdong/Dumango_Browser"
# NB: During the move the releases also lie on Codeberg. Browsers up to 2026.48.170 take a package only from there, so
#     the feed names every package twice: first on git.dumango.com, then on Codeberg for those older browsers.
LEGACY_REPOSITORY_URL = "https://codeberg.org/msdong/Dumango_Browser"


# A package that the browser downloads and installs itself, from the repository's release of its version. The browser
# takes it only with the size and SHA-256 written here, in the signed feed.
def package_download(path, version):
    data = path.read_bytes()
    # NB: The Debian package is built on Ubuntu 26.04, and runs there and on the releases after it, of Ubuntu and of the
    #     distributions based on it or as new as it.
    deb = re.fullmatch(r"dumango-browser_(.+?)(?:-\d+(?:~[a-z0-9.]+)?)?_(amd64|arm64)\.deb", path.name)
    rpm = re.fullmatch(r"dumango-browser-(.+)-\d+\.fc(\d+)\.(x86_64|aarch64)\.rpm", path.name)
    # NB: The Windows installer runs on every 64-bit Windows 10 and 11, so it names no systems. Only browsers from
    #     2026.48.174 on know it, and they take a package only from git.dumango.com.
    windows = re.fullmatch(r"dumango-browser-(.+)-win(64|-arm64)\.exe", path.name)
    if windows and windows.group(1) == version:
        data_size = len(data)
        return [{
            "platform": "Windows",
            "format": "exe",
            "architecture": "x86_64" if windows.group(2) == "64" else "arm64",
            "name": path.name,
            "url": f"{REPOSITORY_URL}/releases/download/{version}/{path.name}",
            "size": data_size,
            "sha256": hashlib.sha256(data).hexdigest(),
        }]
    if deb and deb.group(1) == version:
        kind = {"format": "deb", "architecture": deb.group(2), "systems": [
            {"id": "ubuntu", "min_version_id": "26.04"},
            {"id": "linuxmint", "min_version_id": "23"},
            {"id": "debian", "min_version_id": "14"},
        ]}
    elif rpm and rpm.group(1) == version:
        kind = {"format": "rpm", "architecture": rpm.group(3), "systems": [{"id": "fedora", "version_id": rpm.group(2)}]}
    else:
        raise SystemExit(f"{path.name} is no package of Dumango Browser {version}")
    return [{
        "platform": "Linux",
        **kind,
        "name": path.name,
        "url": f"{repository}/releases/download/{version}/{path.name}",
        "size": len(data),
        "sha256": hashlib.sha256(data).hexdigest(),
    } for repository in (REPOSITORY_URL, LEGACY_REPOSITORY_URL)]



def security_gate_record(version, system):
    base = Path(os.environ.get("XDG_DATA_HOME", Path.home() / ".local" / "share"))
    return base / "dumango" / "security-gate" / f"{version}-{system.lower()}.json"


def version_key(version):
    return tuple(int(part) if part.isdigit() else 0 for part in version.split("."))


def main():
    parser = argparse.ArgumentParser()
    # NB: The key's place is the maintainer's own, so it is given by option or environment, never written down here.
    parser.add_argument("--key", default=os.environ.get("DUMANGO_RELEASE_KEY"), help="Path to the Ed25519 private key in PEM format (or DUMANGO_RELEASE_KEY)")
    parser.add_argument("--days", type=int, default=90, help="How many days the signed feed stays valid")
    parser.add_argument("--release", help="A version to add at the top of the feed, with the source archive of its tag")
    parser.add_argument("--package", action="append", default=[], help="A package of the release that the browser installs itself, uploaded to the release of that version")
    parser.add_argument("--skip-security-gate", action="store_true", help="Sign without the records of security-gate.py, for a feed that adds no release")
    parser.add_argument("--keep-packages", type=int, default=4, help="How many of the newest releases keep their packages in the feed; Codeberg keeps only theirs (see prune_codeberg_releases.py)")
    arguments = parser.parse_args()
    if not arguments.key:
        parser.error("the signing key is needed: --key or DUMANGO_RELEASE_KEY")

    # A release enters the feed only after security-gate.py passed with its version, on Linux, and on Windows too when
    # it brings a Windows installer.
    if arguments.release and not arguments.skip_security_gate:
        systems = ["Linux"] + (["Windows"] if any(Path(package).suffix == ".exe" for package in arguments.package) else [])
        for system in systems:
            record = security_gate_record(arguments.release, system)
            if not record.is_file() or json.loads(record.read_text()).get("version") != arguments.release:
                parser.error(f"the security gate has not passed for {arguments.release} on {system}: run Meta/security-gate.py there and copy {record.name} to {record.parent}")

    feed = json.loads(FEED.read_text())
    if arguments.release and not any(release.get("version") == arguments.release for release in feed.get("releases", [])):
        published = datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
        feed.setdefault("releases", []).insert(0, {
            "version": arguments.release,
            "published": published,
            "downloads": [{
                "platform": "source",
                "name": f"Dumango_Browser-{arguments.release}.tar.gz",
                "url": f"{REPOSITORY_URL}/archive/{arguments.release}.tar.gz",
            }],
            "repositories": {},
        })
    if arguments.package:
        if not arguments.release:
            parser.error("--package needs --release")
        release = next(release for release in feed["releases"] if release.get("version") == arguments.release)
        for package in arguments.package:
            downloads = package_download(Path(package), arguments.release)
            release["downloads"] = [existing for existing in release["downloads"] if existing.get("name") != downloads[0]["name"]] + downloads
    # NB: Only the newest releases keep their packages on Codeberg, so the feed names no package of an older one. Their
    #     entries stay, with the source archive of their tag, which the repository keeps.
    for release in sorted(feed.get("releases", []), key=lambda release: version_key(release["version"]), reverse=True)[arguments.keep_packages:]:
        release["downloads"] = [download for download in release["downloads"] if "/releases/download/" not in download.get("url", "")]
    feed["serial"] = int(feed.get("serial", 0)) + 1
    expires = datetime.datetime.now(datetime.timezone.utc) + datetime.timedelta(days=arguments.days)
    feed["expires"] = expires.strftime("%Y-%m-%dT%H:%M:%SZ")
    FEED.write_text(json.dumps(feed, indent=2, ensure_ascii=False) + "\n")

    with tempfile.NamedTemporaryFile(delete=False) as signature_file:
        signature_path = signature_file.name
    try:
        subprocess.run(
            ["openssl", "pkeyutl", "-sign", "-inkey", arguments.key, "-rawin", "-in", str(FEED), "-out", signature_path],
            check=True,
        )
        signature = Path(signature_path).read_bytes()
    finally:
        os.unlink(signature_path)
    FEED.with_name("releases.json.sig").write_text(base64.b64encode(signature).decode() + "\n")
    print(f"Signed releases.json, serial {feed['serial']}, valid until {feed['expires']}")


if __name__ == "__main__":
    main()
