#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Ladybird developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# With HTTPS-Only Mode on, an http: URL is loaded over HTTPS. A site that has no HTTPS shows a warning, from which the
# user may load it over HTTP until Ladybird quits, or go back. Addresses of the local network keep their http: URL.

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

# Names under .example never resolve, so only the substitutions below answer, and only for http:.
FIRST_SITE = "http://insecure-only.example/"
SECOND_SITE = "http://also-insecure.example/"


def run_test(webdriver_binary):
    class Handler(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            self.send_response(200)
            self.send_header("Content-Type", "text/html")
            self.end_headers()
            self.wfile.write(b"<!doctype html><title>Local</title>")

        def log_message(self, format, *args):
            pass

    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()

    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as directory:
        config = Path(directory) / "config"
        config.mkdir()
        (config / "Settings.json").write_text(json.dumps({"configVariables": {"security.https_only_mode": True}}))

        pages = Path(directory) / "pages"
        pages.mkdir()
        (pages / "first.html").write_text("<!doctype html><title>First over HTTP</title>")
        (pages / "second.html").write_text("<!doctype html><title>Second over HTTP</title>")
        resource_map = Path(directory) / "resource-map.json"
        resource_map.write_text(
            json.dumps(
                {
                    "substitutions": [
                        {"url": FIRST_SITE, "file": str(pages / "first.html"), "content_type": "text/html"},
                        {"url": SECOND_SITE, "file": str(pages / "second.html"), "content_type": "text/html"},
                    ]
                }
            )
        )

        process, port = helpers["launch_webdriver"](
            webdriver_binary, "--headless", "--profile-path", directory, "--resource-map", str(resource_map)
        )
        session = None
        try:
            session = helpers["create_session"](port)

            def command(path, body):
                status, payload, raw = helpers["request"](port, "POST", f"/session/{session}/{path}", body)
                assert status == 200, raw
                return payload["value"]

            def current_url():
                status, payload, raw = helpers["request"](port, "GET", f"/session/{session}/url")
                assert status == 200, raw
                return payload["value"]

            def script(source, *args):
                return command("execute/sync", {"script": source, "args": list(args)})

            def wait_for_url(expected):
                deadline = time.monotonic() + 30
                while time.monotonic() < deadline:
                    if current_url() == expected:
                        return
                    time.sleep(0.1)
                raise AssertionError(f"Timed out waiting for {expected}, at {current_url()}")

            def wait_for(source, what):
                deadline = time.monotonic() + 20
                while time.monotonic() < deadline:
                    if script(source):
                        return
                    time.sleep(0.1)
                raise AssertionError(f"Timed out waiting for {what}")

            def navigate(url):
                # NB: The warning replaces the page that could not load, so the navigation itself may report an error.
                helpers["request"](port, "POST", f"/session/{session}/url", {"url": url})

            # The site has no HTTPS, so the warning names it.
            navigate(FIRST_SITE)
            wait_for_url("about:https-only")
            wait_for("return !document.getElementById('warning').hidden;", "the warning")
            assert script("return document.querySelector('h1 .host').textContent;") == "insecure-only.example"

            # Loading it over HTTP works, and keeps working for this site.
            script("document.getElementById('load-over-http').click();")
            wait_for_url(FIRST_SITE)
            wait_for("return document.title === 'First over HTTP';", "the site over HTTP")
            navigate(FIRST_SITE)
            wait_for_url(FIRST_SITE)

            # Another site is still asked about, and going back leaves it.
            navigate(SECOND_SITE)
            wait_for_url("about:https-only")
            wait_for("return !document.getElementById('warning').hidden;", "the second warning")
            script("document.getElementById('go-back').click();")
            wait_for_url(FIRST_SITE)

            # An address of the local network keeps its http: URL.
            local_url = f"http://127.0.0.1:{server.server_address[1]}/"
            navigate(local_url)
            wait_for_url(local_url)
            wait_for("return document.title === 'Local';", "the local server")

            # Without HTTPS-Only Mode, the site loads over HTTP at once.
            command("url", {"url": "about:settings#privacy"})
            wait_for("return !!document.getElementById('https-only-mode-toggle');", "the settings page")
            wait_for("return document.getElementById('https-only-mode-toggle').checked;", "the toggle to show the setting")
            script("document.getElementById('https-only-mode-toggle').click();")
            deadline = time.monotonic() + 10
            while time.monotonic() < deadline:
                saved = json.loads((config / "Settings.json").read_text())
                if saved.get("configVariables", {}).get("security.https_only_mode") is False:
                    break
                time.sleep(0.1)
            navigate(SECOND_SITE)
            wait_for_url(SECOND_SITE)
            wait_for("return document.title === 'Second over HTTP';", "the site without HTTPS-Only Mode")

            print("PASS: HTTPS-Only Mode upgrades navigations, offers HTTP for sites without HTTPS, and spares local hosts")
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
