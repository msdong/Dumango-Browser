#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause
#
# Pinned extension buttons give way to the address field as in Chrome and Brave: in a narrow window only as many show
# as fit, the others are reached through the puzzle menu, and a hidden one shows while its popup is open.

import argparse
import base64
import io
import json
import os
import runpy
import tempfile
import time
import zipfile
from pathlib import Path

helpers = runpy.run_path(str(Path(__file__).with_name("test-webdriver-delete-session.py")))
EXTENSIONS = 14


def extension_archive(number):
    manifest = {
        "manifest_version": 3,
        "name": f"Überlauf {number}",
        "version": "1.0",
        "action": {"default_popup": "popup.html", "default_title": f"Knopf {number}"},
    }
    buffer = io.BytesIO()
    with zipfile.ZipFile(buffer, "w", zipfile.ZIP_DEFLATED) as archive:
        archive.writestr("manifest.json", json.dumps(manifest))
        archive.writestr("popup.html", "<!DOCTYPE html><meta charset=utf-8><body style='width:200px;height:100px'>Pop-up")
    return base64.b64encode(buffer.getvalue()).decode()


def run_test(webdriver_binary):
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as directory:
        config = Path(directory) / "config"
        config.mkdir()
        (config / "Settings.json").write_text(json.dumps({"firstRunComplete": True}))
        environment = os.environ.copy()
        environment.setdefault("QT_QPA_PLATFORM", "offscreen")
        process, port = helpers["launch_webdriver"](webdriver_binary, "--profile-path", directory, env=environment)
        session = None
        try:
            status, payload, raw = helpers["request"](
                port,
                "POST",
                "/session",
                {"capabilities": {"alwaysMatch": {"ladybird:headless": False, "ladybird:enableTestHooks": True}}},
            )
            assert status == 200, raw
            session = payload["value"]["sessionId"]

            def call(method, path, body=None):
                status, payload, raw = helpers["request"](port, method, f"/session/{session}/{path}", body)
                assert status == 200, raw
                return payload["value"]

            def ui(**arguments):
                return call("POST", "ladybird/browser-ui-command", {"command": "extension-buttons", **arguments})

            def wait_for(check, what, timeout=15):
                deadline = time.monotonic() + timeout
                last = None
                while time.monotonic() < deadline:
                    last = check()
                    if last:
                        return last
                    time.sleep(0.2)
                raise AssertionError(f"timed out waiting for {what}: {last}")

            call("POST", "url", {"url": "about:settings#general"})
            time.sleep(1)
            INSTALL = """
                const done = arguments[arguments.length - 1];
                const listener = event => {
                    if (event.detail.name !== "extensionInstalled") return;
                    document.removeEventListener("WebUIMessage", listener);
                    done(event.detail.data);
                };
                document.addEventListener("WebUIMessage", listener);
                ladybird.sendMessage("installExtension", { data: arguments[0] });
            """
            for number in range(EXTENSIONS):
                installed = call("POST", "execute/async", {"script": INSTALL, "args": [extension_archive(number)]})
                assert installed and "id" in installed, installed
            wait_for(lambda: len(ui()["buttons"]) == EXTENSIONS, "every button")

            def visible_count():
                return sum(1 for button in ui()["buttons"] if button["visible"])

            # A wide window shows every button.
            call("POST", "window/rect", {"width": 1900, "height": 900})
            wait_for(lambda: visible_count() == EXTENSIONS, "every button in a wide window")

            # A narrow one shows only some, the first ones, and keeps the address field readable.
            call("POST", "window/rect", {"width": 900, "height": 900})
            narrow = wait_for(lambda: (count := visible_count()) < EXTENSIONS and count, "fewer buttons in a narrow window")
            buttons = ui()["buttons"]
            assert all(button["visible"] for button in buttons[:narrow]), buttons
            assert 0 < narrow < EXTENSIONS, narrow

            # Pressing a hidden one, as its row in the puzzle menu does, shows its button while its popup is open.
            hidden = buttons[-1]["id"]
            assert ui(press=hidden)["popupOpen"]
            wait_for(lambda: next(b for b in ui()["buttons"] if b["id"] == hidden)["visible"], "the popped-out button")
            assert visible_count() == narrow, ui()["buttons"]
            ui(press=hidden)
            wait_for(lambda: not ui()["popupOpen"], "the popup to close")
            wait_for(lambda: not next(b for b in ui()["buttons"] if b["id"] == hidden)["visible"], "the button to go again")

            # Widening again brings them all back.
            call("POST", "window/rect", {"width": 1900, "height": 900})
            wait_for(lambda: visible_count() == EXTENSIONS, "every button again")
            print("PASS: pinned extension buttons give way to the address field and pop out for their popup")
        finally:
            if session:
                helpers["request"](port, "DELETE", f"/session/{session}")
            process.terminate()
            process.wait(timeout=10)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("webdriver_binary")
    run_test(parser.parse_args().webdriver_binary)
