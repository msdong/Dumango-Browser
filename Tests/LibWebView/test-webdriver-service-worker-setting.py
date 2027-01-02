#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# Service workers are on unless the user turns them off, and the setting changes them and nothing else. A
# frame embedded by another site registers one of its own, kept apart for the site that embeds it, and a site whose
# cookies are blocked registers none.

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

PROBE = "return [typeof navigator.serviceWorker, typeof ServiceWorkerRegistration, typeof document.startViewTransition];"


REGISTER = "navigator.serviceWorker.register('/sw.js').then(() => 'ok', error => error.name)"
FRAME = f"""<!DOCTYPE html><script>{REGISTER}.then(result => parent.postMessage(result, "*"));</script>"""


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        content_type = "text/html"
        if self.path == "/sw.js":
            body, content_type = b"", "text/javascript"
        elif self.path == "/frame":
            body = FRAME.encode()
        elif self.path.startswith("/embed"):
            other = self.path.split("?", 1)[1]
            body = f"""<!DOCTYPE html><script>addEventListener("message", event => window.frameResult = event.data);</script>
<iframe src="{other}/frame"></iframe>""".encode()
        else:
            body = b"<!DOCTYPE html><title>Probe</title>"
        self.send_response(200)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


def probe(webdriver_binary, origin, settings, check=None):
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as directory:
        config = Path(directory) / "config"
        config.mkdir()
        (config / "Settings.json").write_text(json.dumps({"firstRunComplete": True, **settings}))
        process, port = helpers["launch_webdriver"](webdriver_binary, "--headless", "--profile-path", directory)
        session = None
        try:
            status, payload, raw = helpers["request"](port, "POST", "/session", {"capabilities": {"alwaysMatch": {"ladybird:headless": True}}})
            assert status == 200, raw
            session = payload["value"]["sessionId"]

            def call(method, path, body=None):
                status, payload, raw = helpers["request"](port, method, f"/session/{session}/{path}", body)
                assert status == 200, raw
                return payload["value"]

            if check:
                return check(call)
            call("POST", "url", {"url": f"{origin}/"})
            return call("POST", "execute/sync", {"script": PROBE, "args": []})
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
    other = f"http://127.0.0.1:{server.server_address[1]}"
    on = ["object", "function", "function"]
    off = ["undefined", "undefined", "function"]
    turned_off = {"serviceWorkers": False, "appliedMigrations": ["serviceWorkersByDefault"]}
    assert probe(webdriver_binary, origin, {}) == on
    # Being off from the time they were a preview was no choice of the user's; turning them off later sticks.
    assert probe(webdriver_binary, origin, {"serviceWorkers": False}) == on
    assert probe(webdriver_binary, origin, turned_off) == off

    def register(call):
        call("POST", "url", {"url": f"{origin}/"})
        return call("POST", "execute/async", {"script": f"{REGISTER}.then(arguments[0]);", "args": []})

    def register_in_frame(call):
        call("POST", "url", {"url": f"{origin}/embed?{other}"})
        for _ in range(100):
            result = call("POST", "execute/sync", {"script": "return window.frameResult ?? null;", "args": []})
            if result is not None:
                return result
            time.sleep(0.1)
        raise AssertionError("timed out waiting for the frame")

    assert probe(webdriver_binary, origin, {}, register) == "ok"
    assert probe(webdriver_binary, origin, {"content": {"cookiesPerHost": {"localhost": False}}}, register) == "SecurityError"
    assert probe(webdriver_binary, origin, {}, register_in_frame) == "ok"
    server.shutdown()
    print("PASS: service workers are on, the setting changes nothing else, embedded sites get their own, and cookie-blocked ones get none")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("webdriver_binary")
    run_test(parser.parse_args().webdriver_binary)
