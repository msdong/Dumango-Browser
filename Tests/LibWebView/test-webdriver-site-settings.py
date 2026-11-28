#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# The settings of one website show what it keeps, and set its permissions in place of the general ones, until they are
# reset. They are kept with the profile.

import argparse
import base64
import json
import os
import runpy
import subprocess
import sys
import tempfile
import time

from pathlib import Path

helpers = runpy.run_path(str(Path(__file__).with_name("test-webdriver-delete-session.py")))



def run_test(webdriver_binary):
    with tempfile.TemporaryDirectory() as directory:
        profile = Path(directory)
        (profile / "config").mkdir(parents=True)
        (profile / "config" / "Settings.json").write_text(json.dumps({"firstRunComplete": True}))
        process, port = helpers["launch_webdriver"](webdriver_binary, "--headless", "--profile-path", str(profile))
        session = None
        try:
            status, payload, raw = helpers["request"](port, "POST", "/session", {"capabilities": {"alwaysMatch": {"ladybird:headless": True}}})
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
                raise AssertionError(f"timed out waiting for {what}")

            call("POST", "url", {"url": "about:settings?site=https%3A%2F%2Fwww.example.com#site"})
            wait_for("return document.querySelector('#site-settings-host').textContent === 'www.example.com';", "the site's settings")
            options = script("return [...document.querySelectorAll('#site-settings-permissions select')].map(select => select.value);")
            assert options == ["default", "default", "default", "default", "default", "default"], options


            # The microphone is blocked for the site, which the settings keep with the profile.
            script("const select = document.querySelector('#site-setting-microphone'); select.value = 'block'; select.dispatchEvent(new Event('change'));")
            wait_for("return document.querySelector('#site-setting-microphone').closest('.site-settings-row').classList.contains('changed');", "the change")
            for _ in range(50):
                permissions = profile / "config" / "Permissions.json"
                if permissions.exists() and "www.example.com" in permissions.read_text():
                    break
                time.sleep(0.1)
            assert "www.example.com" in (profile / "config" / "Permissions.json").read_text()

            script("const select = document.querySelector('#site-setting-forceDark'); select.value = 'allow'; select.dispatchEvent(new Event('change'));")
            wait_for("return document.querySelectorAll('#site-settings-permissions .changed').length === 2;", "two changes")

            # The choices are all as wide, and the footer keeps its distance from the dialog's edge.
            widths = script("return [...document.querySelectorAll('#site-settings-permissions select')].map(select => select.getBoundingClientRect().width);")
            assert len(set(widths)) == 1, widths
            gap = script("const dialog = document.querySelector('#site-settings-dialog').getBoundingClientRect(); const button = document.querySelector('#site-settings-reset').getBoundingClientRect(); return dialog.bottom - button.bottom;")
            assert gap >= 14, gap
            if os.environ.get("DUMANGO_SCREENSHOT_DIRECTORY"):
                screenshot = call("GET", "screenshot")
                Path(os.environ["DUMANGO_SCREENSHOT_DIRECTORY"], "site-settings.png").write_bytes(base64.b64decode(screenshot))

            # Resetting returns every setting to the default.
            script("document.querySelector('#site-settings-reset').click();")
            wait_for("return document.querySelectorAll('#site-settings-permissions .changed').length === 0;", "the reset")

            # The close button closes the dialog, and it stays closed.
            # NB: The click goes through the page as a pointer's would, so whatever lies over the button would take it.
            element = call("POST", "element", {"using": "css selector", "value": "#site-page-close"})
            element_id = next(iter(element.values()))
            call("POST", f"element/{element_id}/click", {})
            time.sleep(0.5)
            state = script("return [document.querySelector('#site-settings-dialog').open, location.href];")
            assert state[0] is False, state

            print("PASS: the settings of a website override and reset its permissions")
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
