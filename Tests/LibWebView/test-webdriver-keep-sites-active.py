#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Ladybird developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# The memory saver keeps the tabs of the sites on the list "Immer aktiv lassen" loaded, while it unloads other hidden
# tabs. DUMANGO_TEST_DISCARD_HIDDEN_TABS_AFTER_SECONDS makes it unload tabs within seconds, also in a browser that
# WebDriver drives. Tabs are only unloaded by a browser with its UI, which runs offscreen unless
# DUMANGO_TEST_SHOW_WINDOWS is set.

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
        body = b"<!DOCTYPE html><title>Seite</title><p>Seite</p>"
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *arguments):
        pass


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("webdriver_binary")
    arguments = parser.parse_args()

    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Pages)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    port = server.server_address[1]

    environment = dict(os.environ, DUMANGO_TEST_DISCARD_HIDDEN_TABS_AFTER_SECONDS=str(SECONDS_HIDDEN))
    if not environment.get("DUMANGO_TEST_SHOW_WINDOWS"):
        environment["QT_QPA_PLATFORM"] = "offscreen"

    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as directory:
        (Path(directory) / "config").mkdir()
        settings = {"firstRunComplete": True, "tabs": {"keepActiveSites": ["localhost", "kein gültiger Name"]}}
        (Path(directory) / "config/Settings.json").write_text(json.dumps(settings))
        process, webdriver_port = helpers["launch_webdriver"](
            arguments.webdriver_binary, "--profile-path", directory, env=environment
        )
        request = helpers["request"]
        session = None
        try:
            status, payload, raw = request(webdriver_port, "POST", "/session", {"capabilities": {"alwaysMatch": {"ladybird:headless": False}}})
            assert status == 200, raw
            session = payload["value"]["sessionId"]

            def command(method, path, body=None):
                status, payload, raw = request(webdriver_port, method, f"/session/{session}/{path}", body)
                assert status == 200, raw
                return payload["value"]

            # The first tab shows a site that the user keeps active.
            command("POST", "url", {"url": f"http://localhost:{port}/app"})
            kept = command("GET", "window")

            # The second tab shows another site, which the memory saver may unload.
            other = command("POST", "window/new", {"type": "tab"})["handle"]
            command("POST", "window", {"handle": other})
            command("POST", "url", {"url": f"http://127.0.0.1:{port}/seite"})

            # The third tab is the one the user looks at, which hides the others.
            current = command("POST", "window/new", {"type": "tab"})["handle"]
            command("POST", "window", {"handle": current})
            command("POST", "url", {"url": "about:blank"})

            deadline = time.monotonic() + SECONDS_HIDDEN + 30
            while other in command("GET", "window/handles"):
                assert time.monotonic() < deadline, "the hidden tab of another site was not unloaded"
                time.sleep(0.5)

            # The kept tab had as long as the other one, and gets some more seconds to show that it stays.
            time.sleep(SECONDS_HIDDEN + 2)
            handles = command("GET", "window/handles")
            assert kept in handles, f"the tab of a site kept active was unloaded: {handles}"
            print("PASS")
        finally:
            if session:
                request(webdriver_port, "DELETE", f"/session/{session}")
            process.terminate()
            process.wait()
            server.shutdown()


if __name__ == "__main__":
    sys.exit(main())
