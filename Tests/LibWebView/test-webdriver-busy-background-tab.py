#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Ladybird developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# A hidden tab that keeps a processor core busy is unloaded, also with the memory saver off, while a quiet hidden tab
# stays loaded. So does a busy tab that may show notifications, such as one of webmail. DUMANGO_TEST_BUSY_HIDDEN_TAB_SECONDS shortens the waits to seconds.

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
        if self.path.startswith("/busy"):
            # A message channel isn't throttled like timers, so the page keeps a core busy while hidden.
            body = b"<!DOCTYPE html><title>Busy</title><script>const c = new MessageChannel(); c.port1.onmessage = () => { const end = performance.now() + 40; while (performance.now() < end) {} c.port2.postMessage(0); }; c.port2.postMessage(0);</script>"
        else:
            body = b"<!DOCTYPE html><title>Ruhig</title><p>Seite"
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *arguments):
        pass


def hidden_tab_is_unloaded(webdriver_binary, port, path, may_notify=False):
    environment = dict(os.environ, DUMANGO_TEST_BUSY_HIDDEN_TAB_SECONDS=str(SECONDS_HIDDEN))
    if not environment.get("DUMANGO_TEST_SHOW_WINDOWS"):
        environment["QT_QPA_PLATFORM"] = "offscreen"
    with tempfile.TemporaryDirectory() as directory:
        (Path(directory) / "config").mkdir()
        settings = {"firstRunComplete": True, "tabs": {"memorySaverMode": "off"}}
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

            command("POST", "url", {"url": f"http://localhost:{port}{path}"})
            if may_notify:
                command("POST", "permissions", {"descriptor": {"name": "notifications"}, "state": "granted"})
            pinned = command("GET", "window")

            current = command("POST", "window/new", {"type": "tab"})["handle"]
            command("POST", "window", {"handle": current})
            # NB: The tab the user looks at shows another site, so that the hidden tab has a process to itself.
            command("POST", "url", {"url": f"http://127.0.0.1:{port}/ruhig"})

            deadline = time.monotonic() + SECONDS_HIDDEN * 3 + 20
            while time.monotonic() < deadline:
                if pinned not in command("GET", "window/handles"):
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
        assert hidden_tab_is_unloaded(arguments.webdriver_binary, port, "/busy"), "the busy hidden tab stayed loaded"
        assert not hidden_tab_is_unloaded(arguments.webdriver_binary, port, "/ruhig"), "a quiet hidden tab was unloaded"
        assert not hidden_tab_is_unloaded(arguments.webdriver_binary, port, "/busy", may_notify=True), "a busy tab that may notify was unloaded"
        print("PASS")
    finally:
        server.shutdown()


if __name__ == "__main__":
    sys.exit(main())
