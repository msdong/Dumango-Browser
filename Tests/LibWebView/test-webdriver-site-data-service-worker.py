#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# Deleting the data of a site in the settings takes effect at once, without a restart of the browser: its service
# worker stops, its registration and caches are gone, and a reload of its open tab comes from the network.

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

WORKER = b"""
self.addEventListener("install", () => self.skipWaiting());
self.addEventListener("activate", event => event.waitUntil(self.clients.claim()));
self.addEventListener("fetch", event => {
    if (event.request.mode === "navigate")
        event.respondWith(new Response("<!DOCTYPE html><p id=from>worker</p>", { headers: { "Content-Type": "text/html" } }));
});
"""


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path == "/worker.js":
            body, content_type = WORKER, "text/javascript"
        else:
            body, content_type = b"<!DOCTYPE html><p id=from>network</p>", "text/html"
        self.send_response(200)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


STATE = """
    const done = arguments[arguments.length - 1];
    (async () => done({
        from: document.getElementById("from").textContent,
        controlled: !!navigator.serviceWorker.controller,
        registrations: (await navigator.serviceWorker.getRegistrations()).length,
        caches: await caches.keys(),
    }))().catch(error => done(String(error)));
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

            call("POST", "url", {"url": f"{origin}/"})
            registered = call("POST", "execute/async", {"script": """
                const done = arguments[arguments.length - 1];
                navigator.serviceWorker.register("/worker.js")
                    .then(() => navigator.serviceWorker.ready)
                    .then(() => caches.open("app")).then(cache => cache.put("/data", new Response("alt")))
                    .then(() => done("ok"), error => done(String(error)));
            """, "args": []})
            assert registered == "ok", registered
            call("POST", "refresh", {})
            before = call("POST", "execute/async", {"script": STATE, "args": []})
            assert before == {"from": "worker", "controlled": True, "registrations": 1, "caches": ["app"]}, before

            first = call("GET", "window")
            call("POST", "window/new", {"type": "tab"})
            other = [handle for handle in call("GET", "window/handles") if handle != first][0]
            call("POST", "window", {"handle": other})
            call("POST", "url", {"url": "about:settings#privacy"})
            time.sleep(1.5)
            call("POST", "execute/sync", {"script": "ladybird.sendMessage('deleteSiteData', ['localhost'])", "args": []})
            time.sleep(1.5)
            call("POST", "window", {"handle": first})

            # The open tab is no longer controlled, and a reload goes to the network.
            after = call("POST", "execute/async", {"script": STATE, "args": []})
            assert after == {"from": "worker", "controlled": False, "registrations": 0, "caches": []}, after
            call("POST", "refresh", {})
            reloaded = call("POST", "execute/async", {"script": STATE, "args": []})
            assert reloaded == {"from": "network", "controlled": False, "registrations": 0, "caches": []}, reloaded

            print("PASS: deleting a site's data stops its service worker at once")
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
