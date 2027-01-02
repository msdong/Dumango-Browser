#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Ladybird developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# The site data dialog in the settings lists each site with its cookies and stored data. Deleting a site removes its
# cookies, its local storage and what its open pages keep in Cache Storage, and leaves other sites alone.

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


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        body = b"<!DOCTYPE html><title>Site data</title><p>Site data</p>"
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


def run_test(webdriver_binary):
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    server_port = server.server_address[1]

    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as directory:
        config = Path(directory) / "config"
        config.mkdir()
        (config / "Settings.json").write_text(json.dumps({"firstRunComplete": True}))
        process, port = helpers["launch_webdriver"](webdriver_binary, "--headless", "--profile-path", directory)
        session = None
        try:
            session = helpers["create_session"](port)

            def command(path, body):
                status, payload, raw = helpers["request"](port, "POST", f"/session/{session}/{path}", body)
                assert status == 200, raw
                return payload["value"]

            def script(source, *args):
                return command("execute/sync", {"script": source, "args": list(args)})

            def async_script(source, *args):
                return command("execute/async", {"script": source, "args": list(args)})

            def wait_for(source, what, *args):
                deadline = time.monotonic() + 20
                while time.monotonic() < deadline:
                    if script(source, *args):
                        return
                    time.sleep(0.1)
                raise AssertionError(f"Timed out waiting for {what}")

            store = """
                const [name, done] = arguments;
                document.cookie = `${name}=1; max-age=3600; path=/`;
                localStorage.setItem(name, 'x'.repeat(100));
                caches.open(name).then(() => done(true));
            """

            # The page of localhost stays open in its own tab while its data is deleted.
            command("url", {"url": f"http://localhost:{server_port}/"})
            assert async_script(store, "local")
            page_window = helpers["request"](port, "GET", f"/session/{session}/window")[1]["value"]

            # A second site, which keeps its data.
            settings_window = command("window/new", {"type": "tab"})["handle"]
            command("window", {"handle": settings_window})
            command("url", {"url": f"http://127.0.0.1:{server_port}/"})
            assert async_script(store, "address")

            command("url", {"url": "about:settings#siteData"})
            listed = "return !!document.querySelector(`#site-data-list [data-site=\"${arguments[0]}\"]`);"
            wait_for(listed, "localhost to be listed", "localhost")
            wait_for(listed, "the address to be listed", "127.0.0.1")
            description = script(
                "return document.querySelector('#site-data-list [data-site=\"localhost\"] .description').textContent;"
            )
            assert "1 Cookie" in description and "gespeichert" in description, description

            # The search narrows the list.
            script("""
                const search = document.querySelector('#site-data-search');
                search.value = 'local';
                search.dispatchEvent(new Event('input'));
            """)
            assert script("return [...document.querySelectorAll('#site-data-list [data-site]')].map(r => r.dataset.site);") == [
                "localhost"
            ]

            script("document.querySelector('#site-data-list [data-site=\"localhost\"] button').click();")
            wait_for(
                "return !document.querySelector('#site-data-list [data-site=\"localhost\"]') && document.querySelector('#site-data-summary').textContent.includes('Keine Website passt');",
                "localhost to be removed",
            )

            # The other site keeps its data.
            script("""
                const search = document.querySelector('#site-data-search');
                search.value = '';
                search.dispatchEvent(new Event('input'));
            """)
            assert script("return !!document.querySelector('#site-data-list [data-site=\"127.0.0.1\"]');")

            # The open page of localhost lost its cookie, its local storage and its caches.
            command("window", {"handle": page_window})
            wait_for("return document.cookie === '' && localStorage.length === 0;", "the cookie and storage of localhost to go")
            assert async_script("const [done] = arguments; caches.keys().then(keys => done(keys.length));") == 0

            # Deleting all asks once more on the button.
            command("window", {"handle": settings_window})
            script("document.querySelector('#site-data-remove-shown').click();")
            wait_for(
                "return document.querySelector('#site-data-summary').textContent.includes('Keine Website hat Daten');",
                "all sites to be removed",
            )
            print("PASS: the site data dialog lists sites and deletes their cookies, storage and caches")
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
