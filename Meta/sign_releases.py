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
import json
import os
import subprocess
import tempfile

from pathlib import Path

FEED = Path(__file__).resolve().parent / "releases.json"


def main():
    parser = argparse.ArgumentParser()
    # NB: The key's place is the maintainer's own, so it is given by option or environment, never written down here.
    parser.add_argument("--key", default=os.environ.get("DUMANGO_RELEASE_KEY"), help="Path to the Ed25519 private key in PEM format (or DUMANGO_RELEASE_KEY)")
    parser.add_argument("--days", type=int, default=90, help="How many days the signed feed stays valid")
    parser.add_argument("--release", help="A version to add at the top of the feed, with the source archive of its tag")
    arguments = parser.parse_args()
    if not arguments.key:
        parser.error("the signing key is needed: --key or DUMANGO_RELEASE_KEY")

    feed = json.loads(FEED.read_text())
    if arguments.release and not any(release.get("version") == arguments.release for release in feed.get("releases", [])):
        published = datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
        feed.setdefault("releases", []).insert(0, {
            "version": arguments.release,
            "published": published,
            "downloads": [{
                "platform": "source",
                "name": f"Dumango_Browser-{arguments.release}.tar.gz",
                "url": f"https://codeberg.org/msdong/Dumango_Browser/archive/{arguments.release}.tar.gz",
            }],
            "repositories": {},
        })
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
