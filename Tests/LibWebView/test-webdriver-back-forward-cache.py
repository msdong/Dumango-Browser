#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# Going back to a page of the same site shows the page as it was left, from the back/forward cache, with its script
# state and a pageshow event whose persisted is true. A page that has an unload handler, or that its response asked not to
# store, is loaded anew instead.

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

PAGE = """<!DOCTYPE html>
<title>{name}</title>
<p>{name}</p>
<script>
    window.marker = Math.random();
    window.pageshows = [];
    addEventListener("pageshow", event => window.pageshows.push(event.persisted));
    {extra}
</script>
"""

PAGES = {
    "/a": ("A", ""),
    "/b": ("B", ""),
    "/unload": ("Unload", 'addEventListener("unload", () => {});'),
    "/no-store": ("No store", ""),
    "/c": ("C", ""),
    "/d": ("D", ""),
    "/e": ("E", ""),
}


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        name, extra = PAGES.get(self.path, ("Missing", ""))
        body = PAGE.format(name=name, extra=extra).encode()
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(body)))
        if self.path == "/no-store":
            self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


def run_test(webdriver_binary):
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    origin = f"http://127.0.0.1:{server.server_address[1]}"

    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as directory:
        config = Path(directory) / "config"
        config.mkdir()
        (config / "Settings.json").write_text(json.dumps({"firstRunComplete": True}))
        process, port = helpers["launch_webdriver"](webdriver_binary, "--headless", "--profile-path", directory)
        session = None
        try:
            session = helpers["create_session"](port)

            def call(method, path, body=None):
                status, payload, raw = helpers["request"](port, method, f"/session/{session}/{path}", body)
                assert status == 200, raw
                return payload["value"]

            def script(source, *args):
                return call("POST", "execute/sync", {"script": source, "args": list(args)})

            def wait_for_title(title):
                deadline = time.monotonic() + 20
                while time.monotonic() < deadline:
                    if call("GET", "title") == title:
                        return
                    time.sleep(0.05)
                raise AssertionError(f"Timed out waiting for {title}")

            def visit_then_return(path, title):
                call("POST", "url", {"url": f"{origin}{path}"})
                wait_for_title(title)
                marker = script("return window.marker;")
                script(f"location.href = '{origin}/b';")
                wait_for_title("B")
                call("POST", "back", {})
                wait_for_title(title)
                return marker, script("return [window.marker, window.pageshows];")

            # A page of the same site comes back from the cache, as it was left.
            marker, (marker_after, pageshows) = visit_then_return("/a", "A")
            assert marker_after == marker, "the page was loaded anew instead of coming from the back/forward cache"
            assert pageshows == [False, True], pageshows

            # Forward works the same way.
            call("POST", "forward", {})
            wait_for_title("B")
            assert script("return window.pageshows;") == [False, True]

            # A page with an unload handler is loaded anew.
            marker, (marker_after, pageshows) = visit_then_return("/unload", "Unload")
            assert marker_after != marker, "a page with an unload handler came from the back/forward cache"
            assert pageshows == [False], pageshows

            # So is a page whose response asked not to be stored.
            marker, (marker_after, pageshows) = visit_then_return("/no-store", "No store")
            assert marker_after != marker, "a no-store page came from the back/forward cache"

            # The cache keeps the three pages left most recently: going back over four, the oldest is loaded anew.
            call("POST", "url", {"url": f"{origin}/a"})
            wait_for_title("A")
            a_marker = script("return window.marker;")
            for path, title in (("/b", "B"), ("/c", "C"), ("/d", "D"), ("/e", "E")):
                script(f"location.href = '{origin}{path}';")
                wait_for_title(title)
            for title in ("D", "C", "B"):
                call("POST", "back", {})
                wait_for_title(title)
                assert script("return window.pageshows;") == [False, True], title
            call("POST", "back", {})
            wait_for_title("A")
            assert script("return window.marker;") != a_marker, "a page beyond the cache's capacity was kept"

            print("PASS: the back/forward cache restores eligible pages and leaves out the others")
        finally:
            if session is not None:
                helpers["request"](port, "DELETE", f"/session/{session}")
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
            server.shutdown()


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("webdriver_binary")
    run_test(parser.parse_args().webdriver_binary)
