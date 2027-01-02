#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# A modifier key on its own and the shortcuts of the browser, such as reload, give a page no user activation, so that
# reloading a page does not let it ask whether to leave it. Typing on the page does.

import argparse
import json
import runpy
import subprocess
import tempfile

from pathlib import Path

helpers = runpy.run_path(str(Path(__file__).with_name("test-webdriver-delete-session.py")))

CONTROL = ""
SHIFT = ""
F5 = ""


def run_test(webdriver_binary):
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as directory:
        config = Path(directory) / "config"
        config.mkdir()
        (config / "Settings.json").write_text(json.dumps({"firstRunComplete": True}))
        process, port = helpers["launch_webdriver"](webdriver_binary, "--headless", "--profile-path", directory)
        session = None
        try:
            status, payload, raw = helpers["request"](
                port, "POST", "/session", {"capabilities": {"alwaysMatch": {"ladybird:headless": True}}}
            )
            assert status == 200, raw
            session = payload["value"]["sessionId"]

            def call(method, path, body=None):
                status, payload, raw = helpers["request"](port, method, f"/session/{session}/{path}", body)
                assert status == 200, raw
                return payload["value"]

            def press(*keys):
                actions = []
                for key in keys:
                    actions.append({"type": "keyDown", "value": key})
                for key in reversed(keys):
                    actions.append({"type": "keyUp", "value": key})
                call("POST", "actions", {"actions": [{"type": "key", "id": "keyboard", "actions": actions}]})
                call("DELETE", "actions")

            def activated():
                return call("POST", "execute/sync", {"script": "return navigator.userActivation.hasBeenActive", "args": []})

            call("POST", "url", {"url": "data:text/html,<!DOCTYPE html><title>Tasten</title><p>Text"})
            assert activated() is False

            press(CONTROL)
            press(SHIFT)
            press(F5)
            press(CONTROL, "r")
            assert activated() is False, "a modifier or a shortcut of the browser activated the page"

            press("a")
            assert activated() is True, "typing did not activate the page"

            print("PASS: modifier keys and browser shortcuts give a page no user activation")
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
