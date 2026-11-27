#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# A registered service worker runs: it gets install and activate, which wait for the promises the worker extends them
# with, its ServiceWorker object goes through the states, and navigator.serviceWorker.ready resolves. A worker whose
# install fails becomes redundant, and its registration goes.

import argparse
import http.server
import json
import runpy
import subprocess
import tempfile
import threading

from pathlib import Path

helpers = runpy.run_path(str(Path(__file__).with_name("test-webdriver-delete-session.py")))

GOOD_WORKER = b"""
self.addEventListener("install", event => {
    event.waitUntil(new Promise(resolve => setTimeout(resolve, 100)));
});
self.addEventListener("activate", event => {
    event.waitUntil(Promise.resolve());
});
"""
FAILING_WORKER = b"""
self.addEventListener("install", event => {
    event.waitUntil(Promise.reject(new Error("nein")));
});
"""


class Handler(http.server.BaseHTTPRequestHandler):
    def respond(self, body, content_type, status=200):
        self.send_response(status)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        if self.path == "/good/worker.js":
            self.respond(GOOD_WORKER, "text/javascript")
        elif self.path == "/bad/worker.js":
            self.respond(FAILING_WORKER, "text/javascript")
        elif self.path.endswith(".js"):
            self.respond(b"", "text/plain", 404)
        else:
            self.respond(b"<!DOCTYPE html><title>Service Worker</title>", "text/html")

    def log_message(self, *args):
        pass


REGISTER = """
    const [scriptURL, scope, done] = arguments;
    const states = [];
    navigator.serviceWorker.register(scriptURL, { scope }).then(registration => {
        const worker = registration.installing;
        const result = { scope: registration.scope, initialState: worker && worker.state };
        if (!worker) return done({ error: "no installing worker" });
        worker.addEventListener("statechange", () => {
            states.push(worker.state);
            if (worker.state === "redundant") {
                // NB: The registration loses its installing worker in a task after the state change.
                navigator.serviceWorker.getRegistration(scope).then(found => {
                    setTimeout(() => done({ ...result, states, installing: registration.installing, registered: !!found }), 0);
                });
            }
            if (worker.state === "activated") {
                navigator.serviceWorker.ready.then(ready => {
                    done({
                        ...result,
                        states,
                        ready: ready === registration,
                        active: registration.active === worker,
                        scriptURL: worker.scriptURL,
                    });
                });
            }
        });
    }, error => done({ error: error.name }));
"""


def run_test(webdriver_binary):
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    origin = f"http://localhost:{server.server_address[1]}"

    with tempfile.TemporaryDirectory() as directory:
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

            def register(script, scope):
                return call("POST", "execute/async", {"script": REGISTER, "args": [script, scope]})

            call("POST", "url", {"url": f"{origin}/good/"})
            installed = register("/good/worker.js", "/good/")
            assert "error" not in installed, installed
            assert installed["scope"] == f"{origin}/good/", installed
            assert installed["initialState"] == "installing", installed
            assert installed["states"] == ["installed", "activating", "activated"], installed
            assert installed["ready"] and installed["active"], installed
            assert installed["scriptURL"] == f"{origin}/good/worker.js", installed

            call("POST", "url", {"url": f"{origin}/bad/"})
            failed = register("/bad/worker.js", "/bad/")
            assert failed.get("states") == ["redundant"], failed
            assert failed["installing"] is None and not failed["registered"], failed

            # A script that cannot be fetched rejects the registration.
            assert register("/missing/worker.js", "/missing/") == {"error": "SecurityError"}

            print("PASS: service workers install, activate and fail as they should")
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
