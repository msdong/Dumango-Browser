#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# Cache Storage and the registrations of service workers outlive the browser: what a page and a service worker put in
# their caches, with the bodies of the responses and their headers, is there again after a restart of the browser with
# the same profile, and the worker controls the page again and answers its requests, page loads included, also when
# the server is gone.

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
self.addEventListener("install", event => {
    event.waitUntil(caches.open("worker").then(cache => Promise.all([
        cache.addAll(["/resource.txt"]),
        cache.put("/made-by-worker", new Response("vom Worker gemacht", { headers: { "X-Made": "worker" } })),
        cache.put("/app", new Response("<!DOCTYPE html><title>Offline-App</title><p>aus dem Worker</p>", { headers: { "Content-Type": "text/html" } })),
    ])));
});
self.addEventListener("fetch", event => {
    const path = new URL(event.request.url).pathname;
    if (path === "/from-worker" || path === "/app")
        event.respondWith(caches.match(path === "/app" ? "/app" : "/made-by-worker"));
});
"""


class Handler(http.server.BaseHTTPRequestHandler):
    def respond(self, body, content_type):
        self.send_response(200)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        if self.path == "/worker.js":
            self.respond(WORKER, "text/javascript")
        elif self.path == "/resource.txt":
            self.respond("Inhalt vom Server ü".encode(), "text/plain; charset=utf-8")
        else:
            self.respond(b"<!DOCTYPE html><title>Caches</title>", "text/html")

    def log_message(self, *args):
        pass


FILL = """
    const done = arguments[arguments.length - 1];
    (async () => {
        const cache = await caches.open("page");
        await cache.put("/greeting", new Response("Hallo aus dem Cache", { headers: { "X-Test": "eins" } }));
        await cache.add("/resource.txt");
        const registration = await navigator.serviceWorker.register("/worker.js", { scope: "/" });
        const worker = registration.installing || registration.waiting || registration.active;
        if (worker.state !== "activated")
            await new Promise(resolve => worker.addEventListener("statechange", () => worker.state === "activated" && resolve()));
        done(await caches.keys());
    })().catch(error => done({ error: String(error) }));
"""

READ = """
    const done = arguments[arguments.length - 1];
    (async () => {
        const text = async (cacheName, url) => {
            const response = await (await caches.open(cacheName)).match(url);
            return response ? [await response.text(), response.status, response.headers.get("X-Test") || response.headers.get("X-Made") || response.headers.get("Content-Type")] : null;
        };
        done({
            keys: await caches.keys(),
            greeting: await text("page", "/greeting"),
            resource: await text("page", "/resource.txt"),
            workerResource: await text("worker", "/resource.txt"),
            madeByWorker: await text("worker", "/made-by-worker"),
            registration: (await navigator.serviceWorker.getRegistration("/"))?.active?.scriptURL ?? null,
            controller: navigator.serviceWorker.controller?.scriptURL ?? null,
            fromWorker: await (await fetch("/from-worker")).text(),
        });
    })().catch(error => done({ error: String(error) }));
"""


def with_session(webdriver_binary, directory, origin, body):
    process, port = helpers["launch_webdriver"](webdriver_binary, "--headless", "--expose-experimental-interfaces", "--profile-path", directory)
    session = None
    try:
        status, payload, raw = helpers["request"](port, "POST", "/session", {"capabilities": {"alwaysMatch": {"ladybird:headless": True}}})
        assert status == 200, raw
        session = payload["value"]["sessionId"]

        def call(method, path, request_body=None):
            status, payload, raw = helpers["request"](port, method, f"/session/{session}/{path}", request_body)
            assert status == 200, raw
            return payload["value"]

        call("POST", "url", {"url": f"{origin}/"})
        run = lambda source: call("POST", "execute/async", {"script": source, "args": []})
        run.navigate = lambda url: call("POST", "url", {"url": url})
        run.title = lambda: call("GET", "title")
        return body(run)
    finally:
        if session is not None:
            helpers["request"](port, "DELETE", f"/session/{session}")
        process.terminate()
        try:
            process.wait(timeout=10)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()


def run_test(webdriver_binary):
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    origin = f"http://localhost:{server.server_address[1]}"

    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as directory:
        config = Path(directory) / "config"
        config.mkdir()
        (config / "Settings.json").write_text(json.dumps({"firstRunComplete": True}))

        def fill(run):
            keys = run(FILL)
            assert keys == ["page", "worker"], keys
            # NB: The bodies of responses that came from the network are read before the caches are written.
            time.sleep(1)

        with_session(webdriver_binary, directory, origin, fill)

        def read(run):
            result = run(READ)
            # With the server gone, a page of the site still loads, from the worker.
            server.shutdown()
            server.server_close()
            run.navigate(f"{origin}/app")
            result["offlineTitle"] = run.title()
            return result

        result = with_session(webdriver_binary, directory, origin, read)
        assert result["keys"] == ["page", "worker"], result
        assert result["greeting"] == ["Hallo aus dem Cache", 200, "eins"], result
        assert result["resource"] == ["Inhalt vom Server ü", 200, "text/plain; charset=utf-8"], result
        assert result["workerResource"] == ["Inhalt vom Server ü", 200, "text/plain; charset=utf-8"], result
        assert result["madeByWorker"] == ["vom Worker gemacht", 200, "worker"], result
        assert result["registration"] == f"{origin}/worker.js", result
        assert result["controller"] == f"{origin}/worker.js", result
        assert result["fromWorker"] == "vom Worker gemacht", result
        assert result["offlineTitle"] == "Offline-App", result
    print("PASS: Cache Storage and service worker registrations outlive the browser")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("webdriver_binary")
    run_test(parser.parse_args().webdriver_binary)
