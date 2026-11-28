#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# The welcome page finds the other browsers of the user, takes their bookmarks and history over, and saved passwords
# from the file a browser exports them to.

import argparse
import base64
import json
import os
import runpy
import sqlite3
import subprocess
import sys
import tempfile
import time

from pathlib import Path

helpers = runpy.run_path(str(Path(__file__).with_name("test-webdriver-delete-session.py")))


def lay_out_browsers(home):
    firefox = home / ".mozilla" / "firefox"
    profile = firefox / "abc.default-release"
    profile.mkdir(parents=True)
    (firefox / "profiles.ini").write_text("[Profile0]\nName=default\nIsRelative=1\nPath=abc.default-release\nDefault=1\n")
    places = sqlite3.connect(profile / "places.sqlite")
    places.executescript(
        """
        CREATE TABLE moz_places (id INTEGER PRIMARY KEY, url TEXT, title TEXT, last_visit_date INTEGER, hidden INTEGER DEFAULT 0);
        CREATE TABLE moz_bookmarks (id INTEGER PRIMARY KEY, type INTEGER, fk INTEGER, parent INTEGER, position INTEGER, title TEXT, guid TEXT);
        INSERT INTO moz_places VALUES (1, 'https://codeberg.org/', 'Codeberg', 1700000000000000, 0);
        INSERT INTO moz_places VALUES (2, 'https://example.org/', 'Beispiel', 1600000000000000, 0);
        INSERT INTO moz_bookmarks VALUES (1, 2, NULL, 0, 0, '', 'root________');
        INSERT INTO moz_bookmarks VALUES (3, 2, NULL, 1, 1, 'toolbar', 'toolbar_____');
        INSERT INTO moz_bookmarks VALUES (11, 1, 1, 3, 0, 'Codeberg', 'bookmark0001');
        """
    )
    places.commit()
    places.close()

    brave = home / ".config" / "BraveSoftware" / "Brave-Browser" / "Default"
    brave.mkdir(parents=True)
    (brave / "Bookmarks").write_text(
        json.dumps({"roots": {"bookmark_bar": {"children": [{"type": "url", "name": "Wiki", "url": "https://de.wikipedia.org/"}]}}})
    )


def run_test(webdriver_binary):
    with tempfile.TemporaryDirectory() as directory:
        home = Path(directory) / "home"
        lay_out_browsers(home)
        profile = Path(directory) / "profile"
        (profile / "config").mkdir(parents=True)
        (profile / "config" / "Settings.json").write_text(json.dumps({"firstRunComplete": True}))
        environment = {**os.environ, "HOME": str(home), "XDG_CONFIG_HOME": str(home / ".config")}
        process, port = helpers["launch_webdriver"](webdriver_binary, "--headless", "--profile-path", str(profile), env=environment)
        session = None
        try:
            status, payload, raw = helpers["request"](
                port,
                "POST",
                "/session",
                {"capabilities": {"alwaysMatch": {"ladybird:headless": True, "ladybird:enableTestHooks": True}}},
            )
            assert status == 200, raw
            session = payload["value"]["sessionId"]

            def call(method, path, body=None):
                status, payload, raw = helpers["request"](port, method, f"/session/{session}/{path}", body)
                assert status == 200, raw
                return payload["value"]

            def script(source, *args):
                return call("POST", "execute/sync", {"script": source, "args": list(args)})

            def wait_for(source, what):
                for _ in range(100):
                    if script(source):
                        return
                    time.sleep(0.1)
                raise AssertionError(f"timed out waiting for {what}: {script('return document.querySelector(\".import-status\").textContent;')}")

            call("POST", "url", {"url": "about:welcome"})
            wait_for("return document.querySelectorAll('.import-source').length === 2;", "the other browsers")
            names = script("return [...document.querySelectorAll('.import-source-name')].map(name => name.textContent);")
            assert names == ["Firefox", "Brave"], names

            if os.environ.get("DUMANGO_SCREENSHOT_DIRECTORY"):
                screenshot = call("GET", "screenshot")
                Path(os.environ["DUMANGO_SCREENSHOT_DIRECTORY"], "welcome-import.png").write_bytes(base64.b64decode(screenshot))

            script("document.querySelector('.import-start').click();")
            wait_for("return document.querySelector('.import-status').textContent.startsWith('Aus Firefox');", "the import")
            text = script("return document.querySelector('.import-status').textContent;")
            assert text == "Aus Firefox übernommen: 1 Lesezeichen und 2 Seiten aus dem Verlauf.", text

            script(
                "ladybird.sendMessage('importPasswordsCsv', arguments[0]);",
                "name,url,username,password\nCodeberg,https://codeberg.org/login,anna,geheim\n",
            )
            wait_for("return document.querySelector('.import-status').textContent.includes('Passwörter übernommen');", "the passwords")
            answer = call("POST", "ladybird/browser-ui-command", {"command": "password-prompt-answer", "choice": None})
            assert answer["passwords"] == 1, answer

            print("PASS: data of other browsers is taken over on the welcome page")
        finally:
            if session is not None:
                helpers["request"](port, "DELETE", f"/session/{session}")
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("webdriver_binary")
    run_test(parser.parse_args().webdriver_binary)
