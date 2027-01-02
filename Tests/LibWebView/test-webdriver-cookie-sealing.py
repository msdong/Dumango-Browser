#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# A persistent cookie outlives a restart of the browser, but its value is sealed in the profile's database: the file holds
# no cookie value in plain text.

import argparse
import http.server
import json
import runpy
import tempfile
import threading
import time

from pathlib import Path

helpers = runpy.run_path(str(Path(__file__).with_name("test-webdriver-delete-session.py")))
VALUE = "Anmeldung-7f3a9c"


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        body = b"<!DOCTYPE html><title>t</title>"
        self.send_response(200)
        if self.path == "/set":
            self.send_header("Set-Cookie", f"session={VALUE}; Max-Age=3600; Path=/")
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


def run_test(webdriver):
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    origin = f"http://localhost:{server.server_address[1]}"
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as directory:
        config = Path(directory) / "config"
        config.mkdir()
        (config / "Settings.json").write_text(json.dumps({"firstRunComplete": True}))

        def visit(path, wait=0):
            process, port = helpers["launch_webdriver"](webdriver, "--headless", "--profile-path", directory)
            session = helpers["request"](port, "POST", "/session", {"capabilities": {"alwaysMatch": {"ladybird:headless": True}}})[1]["value"]["sessionId"]
            helpers["request"](port, "POST", f"/session/{session}/url", {"url": origin + path})
            cookie = helpers["request"](port, "POST", f"/session/{session}/execute/sync", {"script": "return document.cookie", "args": []})[1]["value"]
            # NB: Cookies reach the database every 30 seconds.
            time.sleep(wait)
            helpers["request"](port, "DELETE", f"/session/{session}")
            process.terminate()
            process.wait()
            return cookie

        assert visit("/set", 33) == f"session={VALUE}"
        databases = list(Path(directory).rglob("*.db"))
        assert databases, "the profile has a database"
        for database in databases:
            assert VALUE.encode() not in database.read_bytes(), f"{database.name} holds the cookie value in plain text"
        assert visit("/") == f"session={VALUE}", "the cookie outlives a restart"
        print("PASS: cookie values are sealed in the profile and outlive a restart")
    server.shutdown()


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("webdriver_binary")
    run_test(parser.parse_args().webdriver_binary)
