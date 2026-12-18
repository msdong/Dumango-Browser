#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# A site that sends the user to an identity provider, where they sign in, and gets them back, finds the provider's
# own cookies in a frame of the provider afterwards, as single sign-on needs. A provider the user only passes through
# without interacting with it stays partitioned.

import argparse
import http.server
import runpy
import subprocess
import tempfile
import threading
import time

from pathlib import Path

helpers = runpy.run_path(str(Path(__file__).with_name("test-webdriver-delete-session.py")))
ELEMENT = "element-6066-11e4-a52e-4f735466cecf"


class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self, *arguments):
        pass

    def do_GET(self):
        port = self.server.server_address[1]
        site = f"http://localhost:{port}"
        provider = f"http://127.0.0.1:{port}"
        pages = {
            "/app": f"""<!doctype html><iframe src="{provider}/frame"></iframe><script>
                window.access = new Promise(resolve => addEventListener("message", event => resolve(event.data)));
            </script>""",
            "/frame": """<!doctype html><script>
                document.hasStorageAccess().then(has => parent.postMessage(has ? "access" : "partitioned", "*"));
            </script>""",
            "/login": f"""<!doctype html><button id="sign-in" onclick="location = '{site}/app'">Anmelden</button>""",
            "/bounce": f"""<!doctype html><script>location = '{site}/app';</script>""",
        }
        body = pages.get(self.path.split("?")[0])
        self.send_response(200 if body else 404)
        self.send_header("Content-Type", "text/html")
        self.end_headers()
        self.wfile.write((body or "").encode())


def frame_access(call):
    for _ in range(200):
        value = call("POST", "execute/async", {"script": "window.access.then(arguments[0]);", "args": []})
        if value:
            return value
        time.sleep(0.05)
    raise AssertionError("The frame never reported")


def wait_for_path(call, path):
    for _ in range(200):
        if call("GET", "url").endswith(path):
            return
        time.sleep(0.05)
    raise AssertionError(f"Never reached {path}")


def run_flow(webdriver_binary, port, sign_in):
    with tempfile.TemporaryDirectory() as directory:
        process, webdriver_port = helpers["launch_webdriver"](webdriver_binary, "--headless", "--profile-path", directory)
        session = None
        try:
            session = helpers["create_session"](webdriver_port)

            def call(method, path, body=None):
                status, payload, raw = helpers["request"](webdriver_port, method, f"/session/{session}/{path}", body)
                assert status == 200, raw
                return payload["value"]

            call("POST", "url", {"url": f"http://localhost:{port}/app"})
            assert frame_access(call) == "partitioned"
            if sign_in:
                call("POST", "url", {"url": f"http://127.0.0.1:{port}/login"})
                button = call("POST", "element", {"using": "css selector", "value": "#sign-in"})
                call("POST", f"element/{button[ELEMENT]}/click", {})
            else:
                call("POST", "url", {"url": f"http://127.0.0.1:{port}/bounce"})
            wait_for_path(call, "/app")
            return frame_access(call)
        finally:
            if session is not None:
                helpers["request"](webdriver_port, "DELETE", f"/session/{session}")
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()


def run_test(webdriver_binary):
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    try:
        port = server.server_address[1]
        assert run_flow(webdriver_binary, port, sign_in=True) == "access"
        assert run_flow(webdriver_binary, port, sign_in=False) == "partitioned"
    finally:
        server.shutdown()
    print("PASS: a provider the user signed in with gets its cookies on the site it sent them back to")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("webdriver_binary")
    run_test(parser.parse_args().webdriver_binary)
