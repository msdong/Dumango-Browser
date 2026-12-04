#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# Keeps only the newest releases on Codeberg or on git.dumango.com (--forge), with their packages, and deletes the release entries of older versions
# with their packages. The git tags stay, and with them the source archives of every version. Without --apply it only
# lists what it would delete. It refuses to delete when Meta/releases.json still names a package of a release it would
# delete, so that the update check never points at a package that is gone; sign the feed with the same --keep first.
#
# The access token comes from CODEBERG_TOKEN (Codeberg) or DUMANGO_GIT_TOKEN (git.dumango.com), never from an option or a
# file in the repository.

import argparse
import json
import os
import sys
import urllib.request

from pathlib import Path

FORGES = {
    "codeberg": ("https://codeberg.org/api/v1/repos/msdong/Dumango_Browser", "CODEBERG_TOKEN"),
    "dumango": ("https://git.dumango.com/api/v1/repos/msdong/Dumango_Browser", "DUMANGO_GIT_TOKEN"),
}
API = FORGES["codeberg"][0]
FEED = Path(__file__).resolve().parent / "releases.json"


def request(method, path, token):
    request = urllib.request.Request(f"{API}{path}", method=method, headers={"Authorization": f"token {token}", "Accept": "application/json", "User-Agent": "dumango-release-tools"})
    with urllib.request.urlopen(request, timeout=60) as response:
        body = response.read()
    return json.loads(body) if body else None


def version_key(version):
    return tuple(int(part) if part.isdigit() else 0 for part in version.split("."))


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--forge", choices=sorted(FORGES), default="codeberg", help="Which forge to prune")
    parser.add_argument("--keep", type=int, default=4, help="How many of the newest releases stay on the forge")
    parser.add_argument("--apply", action="store_true", help="Delete the older releases; without it, only list them")
    arguments = parser.parse_args()
    global API
    API, token_variable = FORGES[arguments.forge]
    token = os.environ.get(token_variable)
    if not token:
        parser.error(f"the access token is needed in {token_variable}")
    if arguments.keep < 1:
        parser.error("--keep must keep at least one release")

    releases = []
    page = 1
    while True:
        batch = request("GET", f"/releases?limit=50&page={page}", token)
        if not batch:
            break
        releases += batch
        page += 1
    releases.sort(key=lambda release: version_key(release["tag_name"]), reverse=True)
    kept, older = releases[: arguments.keep], releases[arguments.keep :]

    feed = json.loads(FEED.read_text())
    named = {
        download["url"].split("/releases/download/")[1].split("/")[0]
        for release in feed.get("releases", [])
        for download in release.get("downloads", [])
        if "/releases/download/" in download.get("url", "")
    }
    still_named = sorted(release["tag_name"] for release in older if release["tag_name"] in named)
    missing = sorted(release["tag_name"] for release in kept if release["tag_name"] not in named)

    print("Keep:  ", ", ".join(release["tag_name"] for release in kept))
    print("Delete:", ", ".join(release["tag_name"] for release in older) or "nothing")
    if missing:
        print("Note: the feed names no package of", ", ".join(missing))
    if still_named:
        sys.exit(f"Refusing: Meta/releases.json still names packages of {', '.join(still_named)}; sign it with --keep-packages {arguments.keep} first")
    if not arguments.apply:
        print("Nothing deleted (run with --apply to delete).")
        return
    for release in older:
        request("DELETE", f"/releases/{release['id']}", token)
        print("Deleted release", release["tag_name"])


if __name__ == "__main__":
    main()
