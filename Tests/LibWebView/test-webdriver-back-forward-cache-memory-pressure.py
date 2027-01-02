#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Ladybird developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# A tab keeps the pages it left for going back and forward, but lets go of them once memory runs short, so that going
# back loads the page again. DUMANGO_TEST_MEMORY_PRESSURE pretends that memory runs short; it takes effect together
# with DUMANGO_TEST_DISCARD_HIDDEN_TABS_AFTER_SECONDS, which is set high here so that no tab is unloaded. A page back
# from the cache must be where the user left it. A window with a single tab lets go of them too, although it has no
# hidden tab to unload. The browser runs with its UI offscreen, as the memory saver only runs with one.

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


class Pages(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        body = b"<!DOCTYPE html><title>Seite</title><p>Seite</p><div style='height: 5000px'></div>"
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *arguments):
        pass


def page_survives_going_back(webdriver_binary, port, memory_pressure, open_other_tab=True):
    environment = dict(os.environ, DUMANGO_TEST_DISCARD_HIDDEN_TABS_AFTER_SECONDS="3600")
    if memory_pressure:
        environment["DUMANGO_TEST_MEMORY_PRESSURE"] = memory_pressure
    if not environment.get("DUMANGO_TEST_SHOW_WINDOWS"):
        environment["QT_QPA_PLATFORM"] = "offscreen"

    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as directory:
        (Path(directory) / "config").mkdir()
        (Path(directory) / "config/Settings.json").write_text(json.dumps({"firstRunComplete": True}))
        process, webdriver_port = helpers["launch_webdriver"](webdriver_binary, "--profile-path", directory, env=environment)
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

            def script(source):
                return command("POST", "execute/sync", {"script": source, "args": []})

            command("POST", "url", {"url": f"http://127.0.0.1:{port}/eins"})
            first = command("GET", "window")
            script("window.mark = 'noch da'; scrollTo(0, 1500); return 1")
            time.sleep(0.5)
            command("POST", "url", {"url": f"http://127.0.0.1:{port}/zwei"})

            # Another tab hides the first one, which the memory saver then looks at every second.
            if open_other_tab:
                other = command("POST", "window/new", {"type": "tab"})["handle"]
                command("POST", "window", {"handle": other})
            time.sleep(4)
            if open_other_tab:
                command("POST", "window", {"handle": first})

            command("POST", "back", {})
            deadline = time.monotonic() + 10
            while not script("return location.pathname") == "/eins":
                assert time.monotonic() < deadline, "going back did not reach the first page"
                time.sleep(0.2)
            mark, scroll_position = script("return [window.mark || null, scrollY]")
            # A page back from the cache is shown where the user left it.
            if mark == "noch da":
                assert scroll_position == 1500, f"the page came back at {scroll_position} instead of where it was left"
            return mark == "noch da"
        finally:
            if session:
                request(webdriver_port, "DELETE", f"/session/{session}")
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
        assert page_survives_going_back(arguments.webdriver_binary, port, None), "the page left was not kept for going back"
        assert not page_survives_going_back(arguments.webdriver_binary, port, "warning"), "the page left was kept although memory ran short"
        assert not page_survives_going_back(arguments.webdriver_binary, port, "critical", open_other_tab=False), "a single tab kept the page left although memory ran out"
        print("PASS")
    finally:
        server.shutdown()


if __name__ == "__main__":
    sys.exit(main())
