#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# What "Element blockieren" hides on a site can be shown again: at once from the bar above the page, one by one or all
# together in the site settings and the context menu, and in the settings. A layer over the page, such as a cookie
# notice, goes with a rule that lets the page scroll again, and every rule still holds after a reload.

import argparse
import http.server
import json
import os
import runpy
import subprocess
import tempfile
import threading
import time

from pathlib import Path

helpers = runpy.run_path(str(Path(__file__).with_name("test-webdriver-delete-session.py")))

PAGE = b"""<!doctype html>
<title>Nachrichten</title>
<style>html { overflow: hidden; } .ad-box { height: 90px; }</style>
<div class="ad-box">Anzeige</div>
<p>Ein Artikel</p>
<div id="sp_message_container_1173394" style="position: fixed; inset: 0; background: rgba(0, 0, 0, 0.5)">
    <iframe srcdoc="Cookies?" style="width: 300px; height: 200px"></iframe>
</div>
"""


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(PAGE)))
        self.end_headers()
        self.wfile.write(PAGE)

    def log_message(self, format, *args):
        pass


def read_settings(profile):
    path = profile / "config" / "Settings.json"
    return json.loads(path.read_text()) if path.exists() else {}


def run_test(webdriver_binary):
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as directory:
        directory = Path(directory)
        server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        threading.Thread(target=server.serve_forever, daemon=True).start()
        site = "127.0.0.1"
        page_url = f"http://{site}:{server.server_port}/"

        # The blocker is on, without any list, so that nothing else hides what the test looks at.
        profile = directory / "profile"
        (profile / "config").mkdir(parents=True)
        (profile / "config" / "Settings.json").write_text(
            json.dumps({"contentBlockers": {"enabled": True, "builtInLists": {"easyList": False}}})
        )

        environment = os.environ.copy()
        environment.setdefault("QT_QPA_PLATFORM", "offscreen")
        process, port = helpers["launch_webdriver"](webdriver_binary, "--profile-path", str(profile), env=environment)
        status, payload, raw = helpers["request"](
            port,
            "POST",
            "/session",
            {"capabilities": {"alwaysMatch": {"ladybird:headless": False, "ladybird:enableTestHooks": True}}},
        )
        assert status == 200, raw
        session = payload["value"]["sessionId"]

        def webdriver(method, path, body=None):
            status, payload, raw = helpers["request"](port, method, f"/session/{session}{path}", body)
            assert status == 200, raw
            return payload["value"]

        def hiding(**arguments):
            return webdriver("POST", "/ladybird/browser-ui-command", {"command": "element-hiding", **arguments})

        def style(selector, property):
            return webdriver(
                "POST",
                "/execute/sync",
                {"script": f"return getComputedStyle(document.querySelector({json.dumps(selector)})).{property};", "args": []},
            )

        def wait_for_style(selector, property, value):
            deadline = time.monotonic() + 15
            while time.monotonic() < deadline:
                if style(selector, property) == value:
                    return
                time.sleep(0.1)
            raise AssertionError(f"{selector} never had {property} {value}, but {style(selector, property)}")

        ad = f"{site}##div.ad-box"
        layer = f'{site}##div[id^="sp_message_container_"]'
        scroll = f"{site}##html:style(overflow: auto !important)"

        try:
            webdriver("POST", "/url", {"url": page_url})
            assert webdriver("GET", "/title") == "Nachrichten"
            state = hiding()
            assert state["rules"] == [] and "bar" not in state and "popoverCount" not in state, state

            # Hiding takes effect on the open page at once, and the bar offers to take it back.
            state = hiding(hide=[ad])
            assert state["rules"] == [ad], state
            assert state["bar"] == f"Element auf {site} ausgeblendet.", state
            assert state["popoverCount"] == "1" and state["popoverRules"] == [ad], state
            wait_for_style(".ad-box", "display", "none")

            state = hiding(undo=True)
            assert state["rules"] == [] and "bar" not in state, state
            wait_for_style(".ad-box", "display", "block")

            # A layer over the page is hidden together with the rule that lets the page scroll again.
            state = hiding(hide=[layer, scroll, ad])
            assert state["bar"] == f"2 Elemente auf {site} ausgeblendet.", state
            assert state["popoverCount"] == "2" and state["popoverRules"] == [layer, scroll, ad], state
            wait_for_style("#sp_message_container_1173394", "display", "none")
            wait_for_style("html", "overflowY", "auto")

            # The rules still hold after a reload.
            webdriver("POST", "/refresh")
            wait_for_style(".ad-box", "display", "none")
            wait_for_style("#sp_message_container_1173394", "display", "none")

            # One element shows again from the site settings, and the bar takes that back as well.
            state = hiding(showRule=ad)
            assert state["rules"] == [layer, scroll], state
            assert state["bar"] == f"Ausgeblendetes Element auf {site} wird wieder angezeigt.", state
            wait_for_style(".ad-box", "display", "block")
            state = hiding(undo=True)
            assert sorted(state["rules"]) == sorted([layer, scroll, ad]), state
            wait_for_style(".ad-box", "display", "none")

            # Everything the user hid on the site shows again, as from the context menu.
            state = hiding(showAgain=True)
            assert state["rules"] == [] and "popoverCount" not in state, state
            assert state["bar"] == f"2 ausgeblendete Elemente auf {site} werden wieder angezeigt.", state
            wait_for_style(".ad-box", "display", "block")
            wait_for_style("#sp_message_container_1173394", "display", "block")
            wait_for_style("html", "overflowY", "hidden")

            # Once its layer shows again, the rule that let the page scroll goes with it, and comes back with it.
            hiding(hide=[layer, scroll])
            state = hiding(showRule=layer)
            assert state["rules"] == [], state
            state = hiding(undo=True)
            assert sorted(state["rules"]) == sorted([layer, scroll]), state
            hiding(showAgain=True)

            # The settings list what was hidden by site, and show it again from there.
            hiding(hide=[ad])
            webdriver("POST", "/url", {"url": "about:settings#blocking"})
            deadline = time.monotonic() + 10
            listed = ""
            while time.monotonic() < deadline:
                listed = webdriver(
                    "POST", "/execute/sync", {"script": "return document.querySelector('#hidden-elements').innerText;", "args": []}
                )
                if site in listed:
                    break
                time.sleep(0.1)
            assert site in listed and "div.ad-box" in listed and "1 Element" in listed, listed
            webdriver(
                "POST",
                "/execute/sync",
                {"script": "document.querySelector('#hidden-elements button').click();", "args": []},
            )
            deadline = time.monotonic() + 10
            while time.monotonic() < deadline and ad in read_settings(profile).get("contentBlockers", {}).get("customFilters", ""):
                time.sleep(0.1)
            assert ad not in read_settings(profile)["contentBlockers"]["customFilters"], read_settings(profile)
        finally:
            try:
                helpers["request"](port, "DELETE", f"/session/{session}")
            finally:
                process.terminate()
                try:
                    process.wait(timeout=10)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait()
                server.shutdown()

    print("PASS: hidden elements can be shown again from the bar, the site settings, the context menu and the settings")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("webdriver_binary")
    run_test(parser.parse_args().webdriver_binary)
