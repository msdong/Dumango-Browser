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
DEFAULT_KEY = Path(os.environ.get("DUMANGO_RELEASE_KEY", "release-key.pem"))


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--key", default=str(DEFAULT_KEY), help="Path to the Ed25519 private key in PEM format")
    parser.add_argument("--days", type=int, default=90, help="How many days the signed feed stays valid")
    arguments = parser.parse_args()

    feed = json.loads(FEED.read_text())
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
