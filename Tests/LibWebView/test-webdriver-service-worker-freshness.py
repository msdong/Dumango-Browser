#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# A service worker that answers a page from its cache with a response the server asked never to be stored, as web mail
# apps do with their start page, does not show content that is out of date: the browser asks the network, and uses the
# worker's answer only while the network cannot be reached. What the worker writes to its cache while the page reloads
# is kept, as the worker finishes its work for the page that goes, and a new worker of the site comes by itself.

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

# Cache first, and the cache refreshed from the network in the background, as many sites do.
WORKER = b"""
self.addEventListener("install", () => self.skipWaiting());
self.addEventListener("activate", event => event.waitUntil(self.clients.claim()));
self.addEventListener("fetch", event => {
    if (event.request.mode !== "navigate")
        return;
    event.respondWith((async () => {
        const cache = await caches.open("shell");
        const cached = await cache.match(event.request.url);
        const refresh = fetch(event.request).then(response => cache.put(event.request.url, response.clone()).then(() => response));
        if (cached) {
            event.waitUntil(refresh.catch(() => {}));
            return cached;
        }
        return refresh;
    })());
});
"""


# The next version of the worker, which the site publishes later. It tells its version.
NEW_WORKER = WORKER + b"""
self.addEventListener("fetch", event => {
    if (new URL(event.request.url).pathname === "/app/version")
        event.respondWith(new Response("2"));
});
"""


class Handler(http.server.BaseHTTPRequestHandler):
    count = 0
    offline = False
    new_worker = False

    def do_GET(self):
        if self.path == "/app/worker.js":
            body = NEW_WORKER if Handler.new_worker else WORKER
            content_type = "text/javascript"
        elif Handler.offline:
            # NB: The connection closes without an answer, as when the network is down.
            self.close_connection = True
            return
        else:
            Handler.count += 1
            body = f"<!DOCTYPE html><title>Posteingang</title><p id=count>{Handler.count}</p>".encode()
            content_type = "text/html"
        self.send_response(200)
        self.send_header("Content-Type", content_type)
        self.send_header("Cache-Control", "no-cache, no-store, max-age=0, must-revalidate")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


REGISTER = """
    const done = arguments[arguments.length - 1];
    navigator.serviceWorker.register("/app/worker.js", { scope: "/app/" })
        .then(() => navigator.serviceWorker.ready)
        .then(() => done("ok"), error => done(String(error)));
"""

CACHED = """
    const done = arguments[arguments.length - 1];
    caches.open("shell").then(cache => cache.keys()).then(keys => done(keys.length), error => done(String(error)));
"""


def run_test(webdriver_binary):
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    origin = f"http://localhost:{server.server_address[1]}"

    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as directory:
        config = Path(directory) / "config"
        config.mkdir()
        (config / "Settings.json").write_text(json.dumps({"firstRunComplete": True}))
        process, port = helpers["launch_webdriver"](webdriver_binary, "--headless", "--profile-path", directory)
        session = None
        try:
            status, payload, raw = helpers["request"](
                port, "POST", "/session", {"capabilities": {"alwaysMatch": {"ladybird:headless": True}}}
            )
            assert status == 200, raw
            session = payload["value"]["sessionId"]

            def call(method, path, body=None):
                status, payload, raw = helpers["request"](port, method, f"/session/{session}/{path}", body)
                assert status == 200, raw
                return payload["value"]

            def shown():
                return call("POST", "execute/sync", {"script": "return document.getElementById('count').textContent", "args": []})

            call("POST", "url", {"url": f"{origin}/app/"})
            assert call("POST", "execute/async", {"script": REGISTER, "args": []}) == "ok"

            # The worker controls the page from now on, and its cache fills as the page loads through it.
            call("POST", "url", {"url": f"{origin}/app/"})
            deadline = time.monotonic() + 10
            while call("POST", "execute/async", {"script": CACHED, "args": []}) != 1 and time.monotonic() < deadline:
                time.sleep(0.2)
            assert call("POST", "execute/async", {"script": CACHED, "args": []}) == 1

            # Every reload and every visit shows what the server has now, not what the worker's cache held.
            for navigate in ("refresh", "url", "refresh"):
                time.sleep(0.5)
                if navigate == "refresh":
                    call("POST", "refresh", {})
                else:
                    call("POST", "url", {"url": f"{origin}/app/"})
                assert shown() == str(Handler.count), (navigate, shown(), Handler.count)

            # Without a network, the worker's answer serves, so that the site still works offline.
            time.sleep(0.5)
            Handler.offline = True
            call("POST", "refresh", {})
            assert shown().isdigit(), shown()
            Handler.offline = False

            # A new worker the site publishes comes as pages of the site load, without the page asking for it.
            Handler.new_worker = True
            time.sleep(11)
            call("POST", "url", {"url": f"{origin}/app/"})
            VERSION = """
                const done = arguments[arguments.length - 1];
                fetch("/app/version").then(response => response.text()).then(done, error => done(String(error)));
            """
            deadline = time.monotonic() + 15
            while call("POST", "execute/async", {"script": VERSION, "args": []}) != "2" and time.monotonic() < deadline:
                time.sleep(0.5)
                call("POST", "refresh", {})
            assert call("POST", "execute/async", {"script": VERSION, "args": []}) == "2"

            print("PASS: a service worker never shows a page the server asked not to store, works offline, and updates")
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
