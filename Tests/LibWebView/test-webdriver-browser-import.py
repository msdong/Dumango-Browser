#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# The welcome page finds the other browsers of the user, takes their bookmarks and history over, and saved passwords
# from the file a browser exports them to.

import argparse
import base64
import hashlib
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


def der(tag, content):
    length = len(content)
    if length < 0x80:
        return bytes([tag, length]) + content
    encoded = length.to_bytes((length.bit_length() + 7) // 8, "big")
    return bytes([tag, 0x80 | len(encoded)]) + encoded + content


def aes_cbc(key, iv, plaintext):
    return subprocess.run(["openssl", "enc", "-aes-256-cbc", "-K", key.hex(), "-iv", iv.hex()], input=plaintext, capture_output=True, check=True).stdout


OID_PBES2 = bytes.fromhex("2a864886f70d01050d")
OID_PBKDF2 = bytes.fromhex("2a864886f70d01050c")
OID_HMAC_SHA256 = bytes.fromhex("2a864886f70d0209")
OID_AES_256_CBC = bytes.fromhex("60864801650304012a")


def pbes2(global_salt, plaintext):
    # As Firefox seals a value in key4.db under an empty primary password.
    salt = os.urandom(32)
    iv = os.urandom(14)
    key = hashlib.pbkdf2_hmac("sha256", hashlib.sha1(global_salt).digest(), salt, 1000, 32)
    ciphertext = aes_cbc(key, bytes([0x04, 0x0E]) + iv, plaintext)
    kdf = der(0x30, der(0x06, OID_PBKDF2) + der(0x30, der(0x04, salt) + der(0x02, (1000).to_bytes(2, "big")) + der(0x02, bytes([32])) + der(0x30, der(0x06, OID_HMAC_SHA256))))
    cipher = der(0x30, der(0x06, OID_AES_256_CBC) + der(0x04, iv))
    return der(0x30, der(0x30, der(0x06, OID_PBES2) + der(0x30, kdf + cipher)) + der(0x04, ciphertext))


def lay_out_firefox_passwords(profile):
    global_salt = os.urandom(20)
    key = os.urandom(32)
    database = sqlite3.connect(profile / "key4.db")
    database.executescript("CREATE TABLE metadata (id TEXT PRIMARY KEY, item1, item2); CREATE TABLE nssPrivate (a11 BLOB, a102 BLOB);")
    database.execute("INSERT INTO metadata VALUES ('password', ?, ?)", (global_salt, pbes2(global_salt, b"password-check")))
    database.execute("INSERT INTO nssPrivate VALUES (?, ?)", (pbes2(global_salt, key), b"\xf8" + b"\x00" * 15))
    database.commit()
    database.close()

    def field(value):
        iv = os.urandom(16)
        sealed = der(0x30, der(0x04, b"\xf8" + b"\x00" * 15) + der(0x30, der(0x06, OID_AES_256_CBC) + der(0x04, iv)) + der(0x04, aes_cbc(key, iv, value.encode())))
        return base64.b64encode(sealed).decode()

    (profile / "logins.json").write_text(json.dumps({"logins": [
        {"hostname": "https://forum.example", "encryptedUsername": field("frieda"), "encryptedPassword": field("Geheimnis 9")},
    ]}))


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
    lay_out_firefox_passwords(profile)

    # The profile the user used last, as Brave's "Local State" names it.
    brave_data = home / ".config" / "BraveSoftware" / "Brave-Browser"
    brave = brave_data / "Profile 3"
    brave.mkdir(parents=True)
    (brave_data / "Local State").write_text(json.dumps({"profile": {"last_used": "Profile 3"}}))
    (brave / "Bookmarks").write_text(
        json.dumps({"roots": {"bookmark_bar": {"children": [{"type": "url", "name": "Wiki", "url": "https://de.wikipedia.org/"}]}}})
    )
    # A saved password as Chromium encrypts it without a keyring ("v10"), and one whose keyring secret is not there.
    key = hashlib.pbkdf2_hmac("sha1", b"peanuts", b"saltysalt", 1, 16)
    encrypted = subprocess.run(
        ["openssl", "enc", "-aes-128-cbc", "-K", key.hex(), "-iv", "20" * 16],
        input=b"Geheimnis 7",
        capture_output=True,
        check=True,
    ).stdout
    logins = sqlite3.connect(brave / "Login Data")
    logins.executescript(
        "CREATE TABLE logins (origin_url TEXT, username_value TEXT, password_value BLOB, blacklisted_by_user INTEGER);"
    )
    logins.execute("INSERT INTO logins VALUES ('https://wiki.example/login', 'bert', ?, 0)", (b"v10" + encrypted,))
    logins.execute("INSERT INTO logins VALUES ('https://other.example/', 'carl', ?, 0)", (b"v11" + encrypted,))
    logins.execute("INSERT INTO logins VALUES ('https://never.example/', '', X'', 1)")
    logins.commit()
    logins.close()


def run_test(webdriver_binary):
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as directory:
        home = Path(directory) / "home"
        lay_out_browsers(home)
        profile = Path(directory) / "profile"
        (profile / "config").mkdir(parents=True)
        (profile / "config" / "Settings.json").write_text(json.dumps({"firstRunComplete": True}))
        # NB: The keyring of the user running the test stays out of it.
        environment = {
            **os.environ,
            "HOME": str(home),
            "XDG_CONFIG_HOME": str(home / ".config"),
            "DBUS_SESSION_BUS_ADDRESS": f"unix:path={directory}/no-bus",
        }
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

            # NB: The passwords come over in a step of their own below.
            script("document.querySelector('input[name=\"import-passwords\"]').checked = false; document.querySelector('.import-start').click();")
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

            # Firefox's saved passwords come over directly too, sealed at once.
            script("document.querySelectorAll('input[name=\"import-source\"]')[0].click();")
            wait_for("return !document.querySelector('.import-passwords-option').hidden;", "the Firefox passwords option")
            script("document.querySelector('input[name=\"import-bookmarks\"]').checked = false; document.querySelector('input[name=\"import-history\"]').checked = false; document.querySelector('input[name=\"import-passwords\"]').checked = true; document.querySelector('.import-start').disabled = false; document.querySelector('.import-start').click();")
            wait_for("return document.querySelector('.import-status').textContent.startsWith('Aus Firefox übernommen: 1 Passwort');", "the Firefox passwords")
            answer = call("POST", "ladybird/browser-ui-command", {"command": "password-prompt-answer", "choice": None})
            assert answer["passwords"] == 2, answer
            saved = (profile / "data" / "Passwords.json").read_text()
            assert "frieda" in saved and "Geheimnis 9" not in saved, saved

            # Brave's own saved passwords come over directly; one that needs the missing keyring secret is counted.
            script("document.querySelectorAll('input[name=\"import-source\"]')[1].click();")
            wait_for("return !document.querySelector('.import-passwords-option').hidden;", "the passwords option")
            script("document.querySelector('input[name=\"import-bookmarks\"]').checked = false; document.querySelector('input[name=\"import-history\"]').checked = false; document.querySelector('.import-start').disabled = false; document.querySelector('.import-start').click();")
            wait_for("return document.querySelector('.import-status').textContent.startsWith('Aus Brave');", "the Brave import")
            text = script("return document.querySelector('.import-status').textContent;")
            assert text == "Aus Brave übernommen: 1 Passwort. 1 Passwort ließ sich nicht entschlüsseln; nimm dafür die Exportdatei.", text
            answer = call("POST", "ladybird/browser-ui-command", {"command": "password-prompt-answer", "choice": None})
            assert answer["passwords"] == 3, answer
            saved = (profile / "data" / "Passwords.json").read_text()
            assert "bert" in saved and "Geheimnis" not in saved, saved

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
