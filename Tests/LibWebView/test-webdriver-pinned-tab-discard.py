#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Ladybird developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# A hidden pinned tab is unloaded by the maximum memory saver and, in the other modes, once memory runs short, but not
# for inactivity alone. DUMANGO_TEST_DISCARD_HIDDEN_TABS_AFTER_SECONDS makes the browser unload tabs within seconds.

import argparse
import http.server
import json
import os
import runpy
import sys
import tempfile
import threading
import time
from pathlib import Path

helpers = runpy.run_path(str(Path(__file__).with_name("test-webdriver-delete-session.py")))
SECONDS_HIDDEN = 3


class Pages(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        body = b"<!DOCTYPE html><title>Angeheftet</title><p>Seite"
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *arguments):
        pass


def pinned_tab_is_unloaded(webdriver_binary, port, mode, pressure=None):
    environment = dict(os.environ, DUMANGO_TEST_DISCARD_HIDDEN_TABS_AFTER_SECONDS=str(SECONDS_HIDDEN))
    if pressure:
        environment["DUMANGO_TEST_MEMORY_PRESSURE"] = pressure
    if not environment.get("DUMANGO_TEST_SHOW_WINDOWS"):
        environment["QT_QPA_PLATFORM"] = "offscreen"
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as directory:
        (Path(directory) / "config").mkdir()
        settings = {"firstRunComplete": True, "tabs": {"memorySaverMode": mode}}
        (Path(directory) / "config/Settings.json").write_text(json.dumps(settings))
        process, webdriver_port = helpers["launch_webdriver"](webdriver_binary, "--profile-path", directory, env=environment)
        request = helpers["request"]
        try:
            capabilities = {"ladybird:headless": False, "ladybird:enableTestHooks": True}
            status, payload, raw = request(webdriver_port, "POST", "/session", {"capabilities": {"alwaysMatch": capabilities}})
            assert status == 200, raw
            session = payload["value"]["sessionId"]

            def command(method, path, body=None):
                status, payload, raw = request(webdriver_port, method, f"/session/{session}/{path}", body)
                assert status == 200, raw
                return payload["value"]

            command("POST", "url", {"url": f"http://localhost:{port}/angeheftet"})
            pinned = command("GET", "window")
            state = command("POST", "ladybird/browser-ui-command", {"command": "pin-tab", "index": 0})
            assert state["tabs"][0]["pinned"], state

            current = command("POST", "window/new", {"type": "tab"})["handle"]
            command("POST", "window", {"handle": current})
            command("POST", "url", {"url": "about:blank"})

            deadline = time.monotonic() + SECONDS_HIDDEN + 15
            while time.monotonic() < deadline:
                if pinned not in command("GET", "window/handles"):
                    # The unloaded tab stays pinned in its place, and loads again once the user selects it.
                    state = command("POST", "ladybird/browser-ui-command", {"command": "tab-groups"})
                    assert len(state["tabs"]) == 2 and state["tabs"][0]["pinned"], state
                    command("POST", "ladybird/browser-ui-command", {"command": "activate-tab", "index": 0})
                    reload_deadline = time.monotonic() + 15
                    while len(command("GET", "window/handles")) < 2:
                        assert time.monotonic() < reload_deadline, "the unloaded pinned tab did not load again"
                        time.sleep(0.5)
                    return True
                time.sleep(0.5)
            return False
        finally:
            request(webdriver_port, "DELETE", f"/session/{session}") if "session" in locals() else None
            process.terminate()
            process.wait()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("webdriver_binary")
    arguments = parser.parse_args()

    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Pages)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    port = server.server_address[1]
    try:
        assert pinned_tab_is_unloaded(arguments.webdriver_binary, port, "maximum"), "the maximum saver kept the pinned tab"
        assert not pinned_tab_is_unloaded(arguments.webdriver_binary, port, "balanced"), "the balanced saver unloaded the pinned tab"
        assert pinned_tab_is_unloaded(arguments.webdriver_binary, port, "balanced", "critical"), "a pinned tab stayed while memory ran out"
        print("PASS")
    finally:
        server.shutdown()


if __name__ == "__main__":
    sys.exit(main())
