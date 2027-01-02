#!/usr/bin/env python3
#
# Copyright (c) 2027, Goozerin <goozerin@mailbox.org>
#
# SPDX-License-Identifier: BSD-2-Clause

# While a page loads, its rendering is updated only every so often. What arrives shortly after such an update has to be
# shown soon all the same, even if the connection stalls right after it and nothing else changes in the page.

import argparse
import http.server
import runpy
import subprocess
import tempfile
import threading
import time

from pathlib import Path

request = runpy.run_path(str(Path(__file__).parent / "test-webdriver-http-error-responses.py"))["request"]
launch_webdriver = runpy.run_path(
    str(Path(__file__).parent.parent / "LibWebView" / "test-webdriver-delete-session.py")
)["launch_webdriver"]

STALL_SECONDS = 10

# NB: The parser only starts once it has seen enough of the page to know its encoding.
HEAD = b"<!DOCTYPE html><meta charset=utf-8><title>Page</title><body>" + b" " * 4096

FIRST_PARTS = {
    "/text-first": HEAD + b"<p>First paragraph</p>",
    "/blank-first": HEAD + b"<div style='height: 5px'></div>",
}

# NB: This reports the larger paragraph once it is painted, and unlike other observers asks for no frames itself.
SECOND_PART = b"""<script>
new PerformanceObserver(list => {
    if (list.getEntries().some(entry => entry.element && entry.element.id === "second"))
        navigator.sendBeacon("/painted");
}).observe({ type: "largest-contentful-paint", buffered: true });
</script><p id=second style="font-size: 60px">Second paragraph</p>"""


class PageHandler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    painted = threading.Event()
    painted_during_stall = {}

    def send_chunk(self, data):
        self.wfile.write(b"%x\r\n%s\r\n" % (len(data), data))
        self.wfile.flush()

    def do_GET(self):
        if self.path not in FIRST_PARTS:
            self.send_response(404)
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        PageHandler.painted.clear()
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Transfer-Encoding", "chunked")
        self.end_headers()
        self.send_chunk(FIRST_PARTS[self.path])
        time.sleep(0.08)
        self.send_chunk(SECOND_PART)
        PageHandler.painted_during_stall[self.path] = PageHandler.painted.wait(STALL_SECONDS)
        self.send_chunk(b"<p>End</p>")
        self.send_chunk(b"")

    def do_POST(self):
        self.rfile.read(int(self.headers.get("Content-Length", 0)))
        PageHandler.painted.set()
        self.send_response(204)
        self.end_headers()

    def log_message(self, format, *args):
        pass


def run_test(webdriver_binary):
    page_server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), PageHandler)
    threading.Thread(target=page_server.serve_forever, daemon=True).start()
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as profile, tempfile.TemporaryFile(mode="w+") as log:
        webdriver, port = launch_webdriver(
            webdriver_binary, "--headless", "--profile-path", profile, output=log, stderr=log
        )
        session_id = None
        try:
            capabilities = {"capabilities": {"alwaysMatch": {"ladybird:headless": True}}}
            session_id = request(port, "POST", "/session", capabilities)["sessionId"]
            for path in FIRST_PARTS:
                url = f"http://127.0.0.1:{page_server.server_port}{path}"
                request(port, "POST", f"/session/{session_id}/url", {"url": url})
                if not PageHandler.painted_during_stall.get(path):
                    raise AssertionError(f"{path}: What had arrived was not painted while the connection stalled")
        except Exception:
            log.seek(0)
            print(log.read())
            raise
        finally:
            try:
                if session_id is not None:
                    request(port, "DELETE", f"/session/{session_id}")
            finally:
                webdriver.terminate()
                try:
                    webdriver.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    webdriver.kill()
                    webdriver.wait()
                page_server.shutdown()
                page_server.server_close()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("webdriver_binary")
    run_test(parser.parse_args().webdriver_binary)


if __name__ == "__main__":
    main()
