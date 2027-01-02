#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# A service worker that enables navigation preload gets the response of a navigation in its fetch event as
# preloadResponse, which the browser fetched with the Service-Worker-Navigation-Preload header while the worker started.
# A navigation the worker does not answer takes that response, without asking the server a second time.

import argparse
import http.server
import json
import runpy
import subprocess
import tempfile
import threading

from pathlib import Path

helpers = runpy.run_path(str(Path(__file__).with_name("test-webdriver-delete-session.py")))

WORKER = b"""
self.addEventListener("activate", event => {
    event.waitUntil((async () => {
        const manager = self.registration.navigationPreload;
        await manager.enable();
        await manager.setHeaderValue("dumango");
    })());
});
self.addEventListener("fetch", event => {
    const url = new URL(event.request.url);
    if (url.pathname === "/np/answered") {
        event.respondWith((async () => {
            const preload = await event.preloadResponse;
            const text = preload ? "preload " + preload.status + " " + (await preload.text()).includes("Server dumango") : "keine";
            return new Response("<!DOCTYPE html><title>" + text + "</title>", { headers: { "Content-Type": "text/html" } });
        })());
    } else if (url.pathname === "/np/broken" || url.pathname === "/np/no-location") {
        // NB: The worker answers with whatever preloadResponse brings, or says that it rejected.
        event.respondWith(event.preloadResponse.then(
            response => url.pathname === "/np/broken" ? new Response("<!DOCTYPE html><title>resolved " + response.status + "</title>", { headers: { "Content-Type": "text/html" } }) : response,
            () => new Response("<!DOCTYPE html><title>rejected</title>", { headers: { "Content-Type": "text/html" } })));
    } else if (url.pathname === "/np/timing") {
        event.respondWith((async () => {
            const preload = await event.preloadResponse;
            await preload.text();
            const entries = performance.getEntriesByName(event.request.url).map(entry => entry.initiatorType + " " + entry.responseStatus + " " + (entry.duration > 0));
            return new Response("<!DOCTYPE html><title>" + JSON.stringify(entries) + "</title>", { headers: { "Content-Type": "text/html" } });
        })());
    } else if (url.pathname === "/np/sub") {
        event.respondWith(event.preloadResponse.then(preload => new Response(String(preload))));
    } else if (url.pathname === "/np/state") {
        // NB: The worker may have started anew for this page, so it asks for the state it set before.
        event.respondWith(self.registration.navigationPreload.getState().then(state => new Response(JSON.stringify(state))));
    }
});
"""


class Handler(http.server.BaseHTTPRequestHandler):
    requests = []

    def respond(self, body, content_type, status=200):
        self.send_response(status)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        header = self.headers.get("Service-Worker-Navigation-Preload")
        Handler.requests.append((self.path, header))
        if self.path == "/np/worker.js":
            self.respond(WORKER, "text/javascript")
        elif self.path == "/np/broken":
            # A complete header block followed by a body with broken chunked encoding, written at once.
            self.wfile.write(b"HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nTransfer-Encoding: chunked\r\n\r\nhello\nworld\n")
            self.close_connection = True
        elif self.path == "/np/no-location":
            # A redirect status without a Location header: the navigation shows its body.
            body = b"<!DOCTYPE html><title>BODY</title>"
            self.send_response(302)
            self.send_header("Content-Type", "text/html")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
        else:
            title = f"Server {header}" if header is not None else "Server ohne Kopfzeile"
            self.respond(f"<!DOCTYPE html><title>{title}</title>".encode(), "text/html")

    def log_message(self, *args):
        pass


REGISTER = """
    const [scriptURL, scope, done] = arguments;
    navigator.serviceWorker.register(scriptURL, { scope }).then(registration => {
        const worker = registration.installing;
        if (!worker) return done({ error: "no installing worker" });
        worker.addEventListener("statechange", () => {
            if (worker.state === "activated")
                done({ state: worker.state });
            else if (worker.state === "redundant")
                done({ error: "redundant" });
        });
    }, error => done({ error: error.name }));
"""

PAGE_STATE = """
    const done = arguments[arguments.length - 1];
    (async () => {
        const registration = await navigator.serviceWorker.ready;
        const manager = registration.navigationPreload;
        const result = { same: manager === registration.navigationPreload, state: await manager.getState() };
        try {
            await manager.setHeaderValue("a\\nb");
            result.invalid = "resolved";
        } catch (error) {
            result.invalid = error.name;
        }
        result.worker = await (await fetch("/np/state")).json();
        result.sub = await (await fetch("/np/sub")).text();
        done(result);
    })().catch(error => done({ error: String(error) }));
"""

DISABLE = """
    const done = arguments[arguments.length - 1];
    navigator.serviceWorker.ready
        .then(registration => registration.navigationPreload.disable().then(() => registration.navigationPreload.getState()))
        .then(state => done(state), error => done({ error: error.name }));
"""


def run_test(webdriver_binary):
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    origin = f"http://localhost:{server.server_address[1]}"

    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as directory:
        config = Path(directory) / "config"
        config.mkdir()
        (config / "Settings.json").write_text(json.dumps({"firstRunComplete": True}))
        process, port = helpers["launch_webdriver"](
            webdriver_binary, "--headless", "--expose-experimental-interfaces", "--profile-path", directory
        )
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

            def visit(path):
                call("POST", "url", {"url": f"{origin}{path}"})
                return call("GET", "title")

            def requests_for(path):
                return [header for request_path, header in Handler.requests if request_path == path]

            call("POST", "url", {"url": f"{origin}/np/"})
            registered = call("POST", "execute/async", {"script": REGISTER, "args": ["/np/worker.js", "/np/"]})
            assert registered == {"state": "activated"}, registered

            # The worker's NavigationPreloadManager reaches the registration, and a page it controls sees what the
            # worker set. The page loads with a preload, which the worker leaves to the network.
            assert visit("/np/page") == "Server dumango"
            state = call("POST", "execute/async", {"script": PAGE_STATE, "args": []})
            assert state == {
                "same": True,
                "state": {"enabled": True, "headerValue": "dumango"},
                "invalid": "TypeError",
                "worker": {"enabled": True, "headerValue": "dumango"},
                "sub": "undefined",
            }, state

            # A navigation the worker answers gets the preload's response in its fetch event.
            title = visit("/np/answered")
            assert title == "preload 200 true", title
            assert requests_for("/np/answered") == ["dumango"], Handler.requests

            # A navigation the worker leaves to the network takes the preload's response, with one request only.
            assert visit("/np/fallback") == "Server dumango"
            assert requests_for("/np/fallback") == ["dumango"], Handler.requests

            # preloadResponse resolves once the headers are in, even when the body then breaks.
            assert visit("/np/broken") == "resolved 200"

            # A redirect without a Location header that the worker answers with keeps its body for the navigation.
            assert visit("/np/no-location") == "BODY"

            # The worker reports the preload's resource timing in its own global object.
            timing = visit("/np/timing")
            assert timing == '["navigation 200 true"]', timing

            # Once disabled, a navigation goes to the network as before, without the header.
            disabled = call("POST", "execute/async", {"script": DISABLE, "args": []})
            assert disabled == {"enabled": False, "headerValue": "dumango"}, disabled
            assert visit("/np/answered") == "keine"
            assert visit("/np/plain") == "Server ohne Kopfzeile"
            assert requests_for("/np/answered") == ["dumango"], Handler.requests
            assert requests_for("/np/plain") == [None], Handler.requests

            print("PASS: navigation preload reaches the worker and the navigation")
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
