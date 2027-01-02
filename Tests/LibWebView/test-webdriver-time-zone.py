#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# Pages see the time zone the settings name, Europe/Berlin unless the user picks another one, and the settings offer
# the choice.

import argparse
import json
import runpy
import subprocess
import tempfile
import time

from pathlib import Path

helpers = runpy.run_path(str(Path(__file__).with_name("test-webdriver-delete-session.py")))

RESOLVED = "return Intl.DateTimeFormat().resolvedOptions().timeZone;"


def time_zone_of_new_page(webdriver_binary, settings):
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as directory:
        config = Path(directory) / "config"
        config.mkdir()
        (config / "Settings.json").write_text(json.dumps({"firstRunComplete": True, **settings}))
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

            call("POST", "url", {"url": "about:settings"})
            for _ in range(100):
                if call("POST", "execute/sync", {"script": "return document.querySelector('#time-zone').value;", "args": []}):
                    break
                time.sleep(0.1)
            selected = call("POST", "execute/sync", {"script": "return document.querySelector('#time-zone').value;", "args": []})
            return call("POST", "execute/sync", {"script": RESOLVED, "args": []}), selected
        finally:
            if session is not None:
                helpers["request"](port, "DELETE", f"/session/{session}")
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()


def run_test(webdriver_binary):
    assert time_zone_of_new_page(webdriver_binary, {}) == ("Europe/Berlin", "Europe/Berlin")
    assert time_zone_of_new_page(webdriver_binary, {"timeZone": "Asia/Tokyo"}) == ("Asia/Tokyo", "Asia/Tokyo")
    # A name the browser does not know falls back to the default.
    assert time_zone_of_new_page(webdriver_binary, {"timeZone": "Mars/Olympus"})[0] == "Europe/Berlin"
    print("PASS: pages see the time zone of the settings")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("webdriver_binary")
    run_test(parser.parse_args().webdriver_binary)
