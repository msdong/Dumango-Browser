#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# Two profiles sync through a folder, and, if a WebDAV address is given, through a WebDAV server: bookmarks, settings
# and passwords reach the other profile, and the place only holds sealed files.

import argparse
import json
import os
import runpy
import tempfile
import time

from pathlib import Path

helpers = runpy.run_path(str(Path(__file__).with_name("test-webdriver-delete-session.py")))

SYNC_PASSWORD = "ein Testpasswort fuer den Sync"


def write_bookmarks(directory, identifier, title, url):
    config = Path(directory) / "config"
    config.mkdir(parents=True, exist_ok=True)
    (config / "Bookmarks.json").write_text(
        json.dumps(
            {
                "version": 1,
                "items": [
                    {"id": identifier, "type": "bookmark", "url": url, "title": title, "dateAdded": 1, "lastModified": 1}
                ],
            }
        )
    )


class Browser:
    def __init__(self, webdriver_binary, directory, graphical):
        arguments = ["--profile-path", str(directory)]
        if not graphical:
            arguments.append("--headless")
        self.process, self.port = helpers["launch_webdriver"](webdriver_binary, *arguments)
        status, payload, raw = helpers["request"](
            self.port, "POST", "/session", {"capabilities": {"alwaysMatch": {"ladybird:headless": not graphical}}}
        )
        assert status == 200, raw
        self.session = payload["value"]["sessionId"]
        self.command("url", {"url": "about:settings#sync"})

    def command(self, path, body=None, method="POST"):
        status, payload, raw = helpers["request"](self.port, method, f"/session/{self.session}/{path}", body)
        assert status == 200, raw
        return payload["value"]

    # Sends a message to the settings page and waits for the answer of the given name that matches the condition.
    def ask(self, name, data, answer, condition="true"):
        return self.command(
            "execute/async",
            {
                "script": f"""
                const [name, data, answer, done] = arguments;
                document.addEventListener('WebUIMessage', function listener(event) {{
                    if (event.detail.name !== answer) return;
                    const value = event.detail.data;
                    if (!({condition})) return;
                    document.removeEventListener('WebUIMessage', listener);
                    done(value);
                }});
                if (data === null) ladybird.sendMessage(name); else ladybird.sendMessage(name, data);
            """,
                "args": [name, data, answer],
            },
        )

    def status(self):
        return self.ask("loadSyncStatus", None, "syncStatus")

    def wait_for_sync(self, after=0):
        deadline = time.monotonic() + 60
        while time.monotonic() < deadline:
            status = self.status()
            if not status["running"] and status.get("lastSync", 0) > after:
                return status
            time.sleep(0.5)
        raise AssertionError(f"The sync did not finish: {status}")

    def sync_now(self):
        before = self.status().get("lastSync", 0)
        time.sleep(0.01)
        self.ask("syncNow", None, "syncStatus")
        return self.wait_for_sync(before)

    def set_up(self, request):
        return self.ask("setUpSync", request, "syncSetUpResult")

    def logins(self):
        return self.ask("loadPasswords", None, "passwords", "Array.isArray(value.logins)")["logins"]

    def import_password(self, site, username, password):
        csv = f"url,username,password\n{site},{username},{password}\n"
        self.ask("importPasswordsCsv", csv, "passwordsImported")

    def settings(self):
        return self.ask("loadCurrentSettings", None, "loadSettings", "Object.hasOwn(value, 'searchEngine')")

    def close(self):
        try:
            helpers["request"](self.port, "DELETE", f"/session/{self.session}")
        finally:
            self.process.terminate()
            self.process.wait()


def read_bookmarks(directory):
    return json.loads((Path(directory) / "config" / "Bookmarks.json").read_text())["items"]


def titles(items):
    return sorted(item.get("title", "") for item in items)


def check_place_is_sealed(files, secrets):
    for path in files:
        data = path.read_bytes()
        for secret in secrets:
            assert secret.encode() not in data, f"{path} holds {secret} in plain text"


def run_sync(webdriver_binary, graphical, place, check_files):
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as root:
        a_directory = Path(root) / "a"
        b_directory = Path(root) / "b"
        write_bookmarks(a_directory, "a-1", "Lesezeichen von A", "https://a.example/")
        write_bookmarks(b_directory, "b-1", "Lesezeichen von B", "https://b.example/")

        a = Browser(webdriver_binary, a_directory, graphical)
        b = None
        try:
            a.import_password("https://konto.example", "anna", "geheimesPasswortA1")
            engine = a.settings()["searchEngine"]
            a.ask("setSearchEngineSettings", {**engine, "engine": "DuckDuckGo"}, "loadSettings",
                  "value.searchEngine && value.searchEngine.engine === 'DuckDuckGo'")

            result = a.set_up({**place, "syncPassword": SYNC_PASSWORD, "createNew": True, "deviceName": "Gerät A"})
            assert result["ok"], result
            a.wait_for_sync()

            b = Browser(webdriver_binary, b_directory, graphical)
            result = b.set_up({**place, "syncPassword": "ein ganz falsches Passwort", "createNew": False})
            assert not result["ok"] and "falsch" in result["error"], result
            result = b.set_up({**place, "syncPassword": SYNC_PASSWORD, "createNew": False, "deviceName": "Gerät B"})
            assert result["ok"], result
            status = b.wait_for_sync()
            assert len(status["devices"]) == 2, status

            # B has what A had, and A's settings won over B's defaults.
            assert [login["username"] for login in b.logins()] == ["anna"], b.logins()
            assert b.settings()["searchEngine"]["engine"] == "DuckDuckGo", (a.settings()["searchEngine"], b.settings()["searchEngine"])
            if graphical:
                assert titles(read_bookmarks(b_directory)) == ["Lesezeichen von A", "Lesezeichen von B"], read_bookmarks(b_directory)

            # A gets B's bookmark; a removal on B reaches A.
            a.sync_now()
            if graphical:
                assert titles(read_bookmarks(a_directory)) == ["Lesezeichen von A", "Lesezeichen von B"], read_bookmarks(a_directory)
            login = b.logins()[0]
            b.ask("deletePassword", login["id"], "passwords", "Array.isArray(value.logins) && value.logins.length === 0")
            b.sync_now()
            a.sync_now()
            assert a.logins() == [], a.logins()

            # Before the change, A kept a copy of its files.
            backups = list((a_directory / "data" / "SyncBackups").iterdir()) if (a_directory / "data" / "SyncBackups").exists() else []
            assert backups, "no backup was made"

            check_files(["geheimesPasswortA1", "Lesezeichen von A", "Gerät A", "konto.example"])

            # Turning the sync off keeps everything.
            a.ask("turnOffSync", None, "syncStatus", "!value.enabled")
            assert a.settings()["searchEngine"]["engine"] == "DuckDuckGo"
        finally:
            a.close()
            if b:
                b.close()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("webdriver_binary")
    parser.add_argument("--graphical", action="store_true")
    parser.add_argument("--webdav", help="Address of a WebDAV test server")
    parser.add_argument("--webdav-user")
    parser.add_argument("--webdav-password")
    parser.add_argument("--webdav-data", help="Directory the WebDAV server keeps its files in")
    args = parser.parse_args()

    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as folder:
        def check_folder(secrets):
            files = [path for path in Path(folder).rglob("*") if path.is_file()]
            names = sorted(str(path.relative_to(folder)) for path in files)
            assert names[-1] == "DumangoSync/sync.json" and len(names) == 3, names
            check_place_is_sealed(files, secrets)

        run_sync(args.webdriver_binary, args.graphical, {"mode": "folder", "folder": folder}, check_folder)
        print("PASS: Two profiles sync through a folder")

    if args.webdav:
        def check_webdav(secrets):
            if args.webdav_data:
                files = [path for path in Path(args.webdav_data).rglob("*") if path.is_file()]
                check_place_is_sealed(files, secrets)

        place = {"mode": "webdav", "url": args.webdav, "username": args.webdav_user, "password": args.webdav_password}
        run_sync(args.webdriver_binary, args.graphical, place, check_webdav)
        print("PASS: Two profiles sync through a WebDAV server")


if __name__ == "__main__":
    main()
