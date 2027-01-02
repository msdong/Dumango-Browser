#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Ladybird developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# Like a tab that Chrome or Brave unloads, a tab is loaded again once after it was ended for its memory use, so that
# the user doesn't run into the limit. Should it reach the limit again soon after, it is a runaway page and stays
# ended. Tabs that may show notifications, such as one of webmail, behave alike.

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
MEMORY_LIMIT_MIB = 400
loads = 0


class Pages(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        global loads
        if self.path.startswith("/grow"):
            loads += 1
            body = b"<!DOCTYPE html><title>Wachsend</title><script>const a = []; setTimeout(() => setInterval(() => { for (let i = 0; i < 8; ++i) a.push(new Uint8Array(8 << 20).fill(1)); }, 100), 1500);</script>"
        else:
            body = b"<!DOCTYPE html><title>Ruhig</title><p>Seite"
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *arguments):
        pass


def loads_of_growing_page(webdriver_binary, port, may_notify):
    global loads
    loads = 0
    environment = dict(os.environ, DUMANGO_TEST_WEB_CONTENT_MEMORY_LIMIT_MIB=str(MEMORY_LIMIT_MIB))
    if not environment.get("DUMANGO_TEST_SHOW_WINDOWS"):
        environment["QT_QPA_PLATFORM"] = "offscreen"
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as directory:
        (Path(directory) / "config").mkdir()
        (Path(directory) / "config/Settings.json").write_text(json.dumps({"firstRunComplete": True}))
        process, webdriver_port = helpers["launch_webdriver"](webdriver_binary, "--profile-path", directory, env=environment)
        request = helpers["request"]
        try:
            capabilities = {"ladybird:headless": False, "ladybird:enableTestHooks": True}
            status, payload, raw = request(webdriver_port, "POST", "/session", {"capabilities": {"alwaysMatch": capabilities}})
            assert status == 200, raw
            session = payload["value"]["sessionId"]

            def command(method, path, body=None):
                status, payload, raw = request(webdriver_port, method, f"/session/{session}/{path}", body)
                return payload.get("value") if status == 200 else None

            command("POST", "url", {"url": f"http://localhost:{port}/ruhig"})
            if may_notify:
                status, payload, raw = request(webdriver_port, "POST", f"/session/{session}/permissions", {"descriptor": {"name": "notifications"}, "state": "granted"})
                assert status == 200, raw
            # NB: The page is loaded without waiting, as the process may be ended before the load completes.
            threading.Thread(target=command, args=("POST", "url", {"url": f"http://localhost:{port}/grow"}), daemon=True).start()
            time.sleep(40)
            return loads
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
        notifying = loads_of_growing_page(arguments.webdriver_binary, port, True)
        assert notifying == 2, f"a tab that may notify was loaded {notifying} times, not twice"
        silent = loads_of_growing_page(arguments.webdriver_binary, port, False)
        assert silent == 2, f"a tab without notifications was loaded {silent} times, not twice"
        print("PASS")
    finally:
        server.shutdown()


if __name__ == "__main__":
    sys.exit(main())
