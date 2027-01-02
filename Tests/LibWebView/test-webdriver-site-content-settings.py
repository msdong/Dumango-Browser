#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# What the user chose for one site holds there: a site kept from running scripts runs none, one kept from cookies
# neither sets nor reads any, and one kept from pop-ups opens none without a click.

import argparse
import http.server
import json
import runpy
import subprocess
import tempfile
import threading
import time

from pathlib import Path

helpers = runpy.run_path(str(Path(__file__).with_name("test-webdriver-delete-session.py")))

PAGE = b"""<!DOCTYPE html><title>Ohne Skript</title>
<script>document.title = "Mit Skript";</script>"""


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        body = PAGE
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Set-Cookie", "vom-server=1; Path=/")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


def with_session(webdriver_binary, origin, content_settings, body):
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as directory:
        config = Path(directory) / "config"
        config.mkdir()
        (config / "Settings.json").write_text(json.dumps({"firstRunComplete": True, "content": content_settings}))
        process, port = helpers["launch_webdriver"](webdriver_binary, "--headless", "--profile-path", directory)
        session = None
        try:
            status, payload, raw = helpers["request"](port, "POST", "/session", {"capabilities": {"alwaysMatch": {"ladybird:headless": True}}})
            assert status == 200, raw
            session = payload["value"]["sessionId"]

            def call(method, path, request_body=None):
                status, payload, raw = helpers["request"](port, method, f"/session/{session}/{path}", request_body)
                assert status == 200, raw
                return payload["value"]

            call("POST", "url", {"url": f"{origin}/"})
            time.sleep(0.5)
            return body(call)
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
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    origin = f"http://localhost:{server.server_address[1]}"

    # By default the page runs its script and keeps its cookie.
    def defaults(call):
        cookies = [cookie["name"] for cookie in call("GET", "cookie")]
        return call("GET", "title"), cookies

    title, cookies = with_session(webdriver_binary, origin, {}, defaults)
    assert title == "Mit Skript", title
    assert "vom-server" in cookies, cookies

    # Kept from scripts and cookies, the site runs no script and gets no cookie.
    blocked = {"javascriptPerHost": {"localhost": False}, "cookiesPerHost": {"localhost": False}}
    title, cookies = with_session(webdriver_binary, origin, blocked, defaults)
    assert title == "Ohne Skript", title
    assert cookies == [], cookies

    # A site's own choice for pop-ups wins over the general one, which WebDriver sets to allow them.
    def pop_up(call):
        call("POST", "execute/sync", {"script": "window.open('/zwei');", "args": []})
        time.sleep(1)
        return len(call("GET", "window/handles"))

    assert with_session(webdriver_binary, origin, {}, pop_up) == 2
    assert with_session(webdriver_binary, origin, {"popUpsPerHost": {"localhost": False}}, pop_up) == 1
    # Kept from pop-ups for the site, it opens none even where pop-ups are not blocked for all sites.
    assert with_session(webdriver_binary, origin, {"blockPopUps": False, "popUpsPerHost": {"localhost": False}}, pop_up) == 1
    assert with_session(webdriver_binary, origin, {"blockPopUps": True, "popUpsPerHost": {"localhost": True}}, pop_up) == 2

    server.shutdown()
    print("PASS: the settings of a site hold for its scripts, cookies and pop-ups")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("webdriver_binary")
    run_test(parser.parse_args().webdriver_binary)
