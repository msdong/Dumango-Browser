#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Ladybird developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# The memory saver unloads a hidden tab, and lets the process that hosted it exit, but keeps a tab with an unsaved
# edit loaded. DUMANGO_TEST_DISCARD_HIDDEN_TABS_AFTER_SECONDS makes it unload tabs within seconds, also in a browser
# that WebDriver drives. Tabs are only unloaded by a browser with its UI, which runs offscreen unless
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
        if self.path.startswith("/form"):
            body = b"<!DOCTYPE html><title>Formular</title><input id=feld>"
        else:
            body = b"<!DOCTYPE html><title>Seite</title><p>" + b"<div>Zeile</div>" * 2000
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *arguments):
        pass


def web_content_pids(root):
    children = {}
    for entry in Path("/proc").iterdir():
        if not entry.name.isdigit():
            continue
        try:
            stat = (entry / "stat").read_text().rsplit(")", 1)[1].split()
            children.setdefault(int(stat[1]), []).append(int(entry.name))
        except OSError:
            pass
    found, stack = set(), [root]
    while stack:
        for child in children.get(stack.pop(), []):
            stack.append(child)
            try:
                if Path(f"/proc/{child}/comm").read_text().strip() == "WebContent":
                    found.add(child)
            except OSError:
                pass
    return found


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("webdriver_binary")
    arguments = parser.parse_args()

    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Pages)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    port = server.server_address[1]

    environment = dict(os.environ, DUMANGO_TEST_DISCARD_HIDDEN_TABS_AFTER_SECONDS=str(SECONDS_HIDDEN))
    # NB: The windows stay off the screen unless asked for.
    if not environment.get("DUMANGO_TEST_SHOW_WINDOWS"):
        environment["QT_QPA_PLATFORM"] = "offscreen"

    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as directory:
        (Path(directory) / "config").mkdir()
        (Path(directory) / "config/Settings.json").write_text(json.dumps({"firstRunComplete": True}))
        process, webdriver_port = helpers["launch_webdriver"](
            arguments.webdriver_binary, "--profile-path", directory, env=environment
        )
        request = helpers["request"]
        try:
            status, payload, raw = request(webdriver_port, "POST", "/session", {"capabilities": {"alwaysMatch": {"ladybird:headless": False}}})
            assert status == 200, raw
            session = payload["value"]["sessionId"]

            def command(method, path, body=None):
                status, payload, raw = request(webdriver_port, method, f"/session/{session}/{path}", body)
                assert status == 200, raw
                return payload["value"]

            # The first tab shows a page of its own site, and so has a process to itself.
            command("POST", "url", {"url": f"http://localhost:{port}/seite"})
            first = command("GET", "window")
            pids_before = web_content_pids(process.pid)

            # The second tab holds an unsaved edit, which keeps it loaded.
            form = command("POST", "window/new", {"type": "tab"})["handle"]
            command("POST", "window", {"handle": form})
            command("POST", "url", {"url": f"http://127.0.0.1:{port}/form"})
            field = command("POST", "element", {"using": "css selector", "value": "#feld"})
            field_id = next(iter(field.values()))
            command("POST", f"element/{field_id}/value", {"text": "nicht gespeichert"})

            # The third tab is the one the user looks at, which hides the others.
            current = command("POST", "window/new", {"type": "tab"})["handle"]
            command("POST", "window", {"handle": current})
            command("POST", "url", {"url": "about:blank"})

            deadline = time.monotonic() + SECONDS_HIDDEN + 30
            while first in command("GET", "window/handles"):
                assert time.monotonic() < deadline, "the hidden tab was not unloaded"
                time.sleep(0.5)

            handles = command("GET", "window/handles")
            assert form in handles, f"the tab with an unsaved edit was unloaded: {handles}"
            assert current in handles, handles

            # Unloading the tab lets the process that hosted only it exit.
            deadline = time.monotonic() + 15
            while not pids_before - web_content_pids(process.pid):
                assert time.monotonic() < deadline, "no process exited after the tab was unloaded"
                time.sleep(0.5)
            print("PASS")
        finally:
            request(webdriver_port, "DELETE", f"/session/{session}") if "session" in locals() else None
            process.terminate()
            process.wait()
            server.shutdown()


if __name__ == "__main__":
    sys.exit(main())
