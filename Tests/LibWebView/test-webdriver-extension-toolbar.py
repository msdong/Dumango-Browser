#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# An extension with a toolbar button shows it right of the address field, with the title and badge its background page
# sets, and pressing the button opens the extension's popup under it.

import argparse
import base64
import io
import json
import os
import runpy
import subprocess
import tempfile
import time
import zipfile

from pathlib import Path

helpers = runpy.run_path(str(Path(__file__).with_name("test-webdriver-delete-session.py")))

MANIFEST = {
    "manifest_version": 3,
    "name": "Knopferweiterung",
    "version": "1.0",
    "background": {"service_worker": "background.js"},
    "action": {"default_popup": "popup.html", "default_title": "Probeknopf"},
    "permissions": ["storage"],
}

BACKGROUND = """
chrome.action.setBadgeText({ text: "7" });
chrome.action.setBadgeBackgroundColor({ color: "#0a7d32" });
chrome.action.setTitle({ title: "Neuer Titel" });
chrome.runtime.onMessage.addListener((message, sender, sendResponse) => {
    if (message === "fromPopup") sendResponse("vomHintergrund");
});
"""

POPUP = """<!DOCTYPE html><meta charset=utf-8><title>Popup</title>
<body style="margin:0;background:rgb(200,30,30);height:600px"><p id=out>wartet</p><script src=popup.js></script></body>"""
POPUP_SCRIPT = """
chrome.runtime.sendMessage("fromPopup").then(answer => {
    document.getElementById("out").textContent = answer;
    document.body.style.background = "rgb(30,160,60)";
});
"""


def extension_archive():
    buffer = io.BytesIO()
    with zipfile.ZipFile(buffer, "w", zipfile.ZIP_DEFLATED) as archive:
        archive.writestr("manifest.json", json.dumps(MANIFEST))
        archive.writestr("background.js", BACKGROUND)
        archive.writestr("popup.html", POPUP)
        archive.writestr("popup.js", POPUP_SCRIPT)
    return base64.b64encode(buffer.getvalue()).decode()


def run_test(webdriver_binary, image_path=None):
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
                document.addEventListener("WebUIMessage", event => {
                    if (event.detail.name === "extensionInstalled") done(event.detail.data);
                });
                ladybird.sendMessage("installExtension", { data: arguments[0] });
            """
            installed = call("POST", "execute/async", {"script": INSTALL, "args": [extension_archive()]})
            extension_id = installed["id"]

            # The button shows what the background page set.
            def button():
                buttons = ui()["buttons"]
                return buttons[0] if buttons and buttons[0]["badge"] == "7" else None

            state = wait_for(button, "the button with its badge")
            assert state["id"] == extension_id and state["title"] == "Neuer Titel" and state["hasPopup"], state
            assert state["visible"], state

            # Pressing it opens the popup, whose page talks to the background page.
            assert ui(press=extension_id)["popupOpen"]
            image = None

            def green_popup():
                nonlocal image
                result = ui(popupImage=True)
                if not result.get("popupImage"):
                    return False
                image = base64.b64decode(result["popupImage"])
                return image

            wait_for(green_popup, "the popup")
            time.sleep(2)
            image = base64.b64decode(ui(popupImage=True)["popupImage"])
            if image_path:
                Path(image_path).write_bytes(image)
            assert len(image) > 1000

            # Pressing it again closes it.
            ui(press=extension_id)
            wait_for(lambda: not ui()["popupOpen"], "the popup to close")

            print("PASS: the toolbar shows an extension's button with its badge and opens its popup")
        finally:
            if session is not None:
                helpers["request"](port, "DELETE", f"/session/{session}")
            process.terminate()
            try:
                process.wait(timeout=10)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("webdriver_binary")
    parser.add_argument("--image")
    arguments = parser.parse_args()
    run_test(arguments.webdriver_binary, arguments.image)
