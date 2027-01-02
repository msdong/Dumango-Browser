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
import time
import tempfile
import threading
import urllib.parse

from pathlib import Path

helpers = runpy.run_path(str(Path(__file__).with_name("test-webdriver-delete-session.py")))

GOOD_WORKER = b"""
self.addEventListener("install", event => {
    event.waitUntil(new Promise(resolve => setTimeout(resolve, 100)));
});
self.addEventListener("activate", event => {
    event.waitUntil(Promise.resolve());
});
self.addEventListener("fetch", event => {
    const url = new URL(event.request.url);
    if (url.pathname === "/good/hello")
        event.respondWith(new Response("aus dem Worker " + event.request.method, { headers: { "X-Worker": "ja" } }));
    else if (url.pathname === "/good/cached")
        // NB: Cache Storage does not outlive the worker yet, so the entry is put first.
        event.respondWith(caches.open("v1")
            .then(cache => cache.put(event.request, new Response("aus dem Cache")).then(() => cache))
            .then(cache => cache.match(event.request)));
    else if (url.pathname === "/good/broken")
        event.respondWith(Promise.reject(new Error("kaputt")));
    else if (url.origin !== self.location.origin)
        // NB: A cross-origin request without CORS gets an opaque response, which the worker passes on as it is.
        event.respondWith(fetch(event.request));
});
// A message is answered on the port it brings, and to every client the worker knows.
self.addEventListener("message", async event => {
    if (event.ports[0])
        event.ports[0].postMessage("Antwort auf " + event.data);
    const clients = await self.clients.matchAll({ type: "window" });
    const found = clients.length ? await self.clients.get(clients[0].id) : undefined;
    for (const client of clients)
        client.postMessage({ echo: event.data, url: client.url, type: client.type, found: found && found.id === client.id });
    await self.clients.claim();
});
// A click on its notification gets the data it was shown with, and may open a window.
self.addEventListener("notificationclick", event => {
    event.notification.close();
    event.waitUntil((async () => {
        let opened;
        try {
            opened = await clients.openWindow("/good/opened");
        } catch (error) {
            opened = error.name;
        }
        await fetch("/good/clicked?" + encodeURIComponent(JSON.stringify({ title: event.notification.title, data: event.notification.data, opened })));
    })());
});
// A push message is told to every client, with whether the worker could show its notification.
self.addEventListener("push", event => {
    event.waitUntil((async () => {
        let shown;
        try {
            await self.registration.showNotification("Push", { body: event.data ? event.data.text() : "", data: { chat: 7 } });
            shown = true;
        } catch (error) {
            shown = error.name;
        }
        // NB: The server hears of the message too, for a worker that runs without a page of its own.
        await fetch("/good/pushed?" + encodeURIComponent(event.data ? event.data.text() : "") + "&shown=" + shown);
        const clients = await self.clients.matchAll({ type: "window" });
        for (const client of clients)
            client.postMessage({ push: event.data ? event.data.text() : null, json: event.data ? event.data.json() : null, scope: self.registration.scope, shown });
    })());
});
"""
FAILING_WORKER = b"""
self.addEventListener("install", event => {
    event.waitUntil(Promise.reject(new Error("nein")));
});
"""


class Handler(http.server.BaseHTTPRequestHandler):
    pushed = []
    clicked = []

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
        elif self.path.startswith("/good/clicked?"):
            Handler.clicked.append(urllib.parse.unquote(self.path[len("/good/clicked?"):]))
            self.respond(b"", "text/plain")
        elif self.path.startswith("/good/pushed?"):
            Handler.pushed.append(self.path[len("/good/pushed?"):])
            self.respond(b"", "text/plain")
        elif self.path.startswith("/good/"):
            self.respond(b"vom Server", "text/plain")
        elif self.path == "/cross/script.js":
            self.respond(b"window.crossOriginScript = 42;", "text/javascript")
        elif self.path == "/cross/secret":
            self.respond(b"geheim", "text/plain")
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


MESSAGES = """
    const done = arguments[arguments.length - 1];
    (async () => {
        const worker = navigator.serviceWorker.controller;
        const fromClient = new Promise(resolve => navigator.serviceWorker.addEventListener("message", event => resolve(event.data)));
        const channel = new MessageChannel();
        const onPort = new Promise(resolve => (channel.port1.onmessage = event => resolve(event.data)));
        worker.postMessage("Hallo", [channel.port2]);
        done({ port: await onPort, client: await fromClient });
    })().catch(error => done({ error: String(error) }));
"""


FETCHES = """
    const done = arguments[arguments.length - 1];
    (async () => {
        const hello = await fetch("/good/hello");
        const result = {
            controller: navigator.serviceWorker.controller && navigator.serviceWorker.controller.scriptURL,
            hello: [await hello.text(), hello.headers.get("X-Worker")],
            cached: await (await fetch("/good/cached")).text(),
            network: await (await fetch("/good/other")).text(),
        };
        try {
            await fetch("/good/broken");
            result.broken = "resolved";
        } catch (error) {
            result.broken = error.name;
        }
        done(result);
    })().catch(error => done({ error: String(error) }));
"""


# A classic script from another origin, which the worker answers with the opaque response of its own fetch, runs as it
# would without a worker. The page still cannot read an opaque response.
CROSS_ORIGIN = """
    const [other, done] = arguments;
    (async () => {
        const loaded = await new Promise(resolve => {
            const script = document.createElement("script");
            script.src = other + "/cross/script.js";
            script.onload = () => resolve("load");
            script.onerror = () => resolve("error");
            document.head.append(script);
        });
        const opaque = await fetch(other + "/cross/secret", { mode: "no-cors" });
        done({ loaded, value: window.crossOriginScript ?? null, type: opaque.type, status: opaque.status, body: await opaque.text() });
    })().catch(error => done({ error: String(error) }));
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
            webdriver_binary, "--headless", "--expose-experimental-interfaces", "--expose-internals-object", "--profile-path", directory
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

            # A page loaded in the scope of the active worker is controlled by it, and its requests go through it.
            call("POST", "url", {"url": f"{origin}/good/page"})
            controlled = call("POST", "execute/async", {"script": FETCHES, "args": []})
            assert controlled == {
                "controller": f"{origin}/good/worker.js",
                "hello": ["aus dem Worker GET", "ja"],
                "cached": "aus dem Cache",
                "network": "vom Server",
                "broken": "TypeError",
            }, controlled

            other = origin.replace("localhost", "127.0.0.1")
            cross_origin = call("POST", "execute/async", {"script": CROSS_ORIGIN, "args": [other]})
            assert cross_origin == {"loaded": "load", "value": 42, "type": "opaque", "status": 0, "body": ""}, cross_origin

            # A page and its worker talk through postMessage, on a port of their own and through the Clients API.
            messages = call("POST", "execute/async", {"script": MESSAGES, "args": []})
            assert messages == {
                "port": "Antwort auf Hallo",
                "client": {"echo": "Hallo", "url": f"{origin}/good/page", "type": "window", "found": True},
            }, messages

            # Its registration shows notifications once they are allowed, and rejects without permission.
            NOTIFY = """
                const done = arguments[arguments.length - 1];
                navigator.serviceWorker.ready.then(async registration => {
                    const result = {};
                    try {
                        await registration.showNotification("Erinnerung", { body: "Text" });
                        result.shown = true;
                    } catch (error) {
                        result.error = error.name;
                    }
                    result.list = (await registration.getNotifications()).length;
                    done(result);
                });
            """
            assert call("POST", "execute/async", {"script": NOTIFY, "args": []}) == {"error": "TypeError", "list": 0}

            # Its push manager checks what a site asks for before the browser does, and a browser run by automation
            # never reaches the push service.
            PUSH = """
                const done = arguments[arguments.length - 1];
                navigator.serviceWorker.ready.then(async registration => {
                    const manager = registration.pushManager;
                    const key = new Uint8Array(65);
                    key[0] = 4;
                    const attempt = async options => {
                        try {
                            return (await manager.subscribe(options)).endpoint;
                        } catch (error) {
                            return error.name;
                        }
                    };
                    done({
                        same: manager === registration.pushManager,
                        encodings: PushManager.supportedContentEncodings,
                        state: await manager.permissionState({ userVisibleOnly: true }),
                        silent: await attempt({ userVisibleOnly: false, applicationServerKey: key }),
                        text: await attempt({ userVisibleOnly: true, applicationServerKey: "!!!" }),
                        short: await attempt({ userVisibleOnly: true, applicationServerKey: new Uint8Array(10) }),
                        subscribed: await attempt({ userVisibleOnly: true, applicationServerKey: key }),
                        current: await manager.getSubscription(),
                    });
                });
            """
            expected = {
                "same": True,
                "encodings": ["aes128gcm"],
                "silent": "NotAllowedError",
                "text": "InvalidCharacterError",
                "short": "InvalidAccessError",
                "current": None,
            }
            push = call("POST", "execute/async", {"script": PUSH, "args": []})
            assert push == {**expected, "state": "prompt", "subscribed": "NotAllowedError"}, push

            call("POST", "permissions", {"descriptor": {"name": "notifications"}, "state": "granted"})
            assert call("POST", "execute/async", {"script": NOTIFY, "args": []}) == {"shown": True, "list": 0}
            push = call("POST", "execute/async", {"script": PUSH, "args": []})
            assert push == {**expected, "state": "granted", "subscribed": "AbortError"}, push

            # A push message reaches the worker as a push event with its data, and the worker shows a notification.
            DELIVER = """
                const done = arguments[arguments.length - 1];
                navigator.serviceWorker.addEventListener("message", event => {
                    if ("push" in event.data)
                        done(event.data);
                });
                internals.deliverPushMessageForTesting(location.origin + "/good/", JSON.stringify({ text: "Hallo Push" }));
            """
            delivered = call("POST", "execute/async", {"script": DELIVER, "args": []})
            assert delivered == {
                "push": '{"text":"Hallo Push"}',
                "json": {"text": "Hallo Push"},
                "scope": f"{origin}/good/",
                "shown": True,
            }, delivered
            assert Handler.pushed == ["%7B%22text%22%3A%22Hallo%20Push%22%7D&shown=true"], Handler.pushed

            # A click on that notification reaches the worker with its data, which may open a window while it handles it.
            call("POST", "execute/sync", {"script": "internals.clickServiceWorkerNotificationForTesting()", "args": []})
            deadline = time.monotonic() + 10
            while not Handler.clicked and time.monotonic() < deadline:
                time.sleep(0.1)
            assert [json.loads(entry) for entry in Handler.clicked] == [{"title": "Push", "data": {"chat": 7}, "opened": None}], Handler.clicked

            # Without a page of the website, the browser runs its worker in a hidden host for the message.
            other = origin.replace("localhost", "127.0.0.1")
            call("POST", "url", {"url": f"{other}/elsewhere"})
            call("POST", "execute/sync", {"script": f"internals.deliverPushMessageThroughBrowserForTesting('{origin}/good/', 'Hintergrund')", "args": []})
            deadline = time.monotonic() + 10
            while len(Handler.pushed) < 2 and time.monotonic() < deadline:
                time.sleep(0.1)
            assert Handler.pushed[1:] == ["Hintergrund&shown=true"], Handler.pushed
            call("POST", "url", {"url": f"{origin}/good/"})

            call("POST", "url", {"url": f"{origin}/bad/"})
            failed = register("/bad/worker.js", "/bad/")
            assert failed.get("states") == ["redundant"], failed
            assert failed["installing"] is None and not failed["registered"], failed

            # A script that cannot be fetched rejects the registration, with a TypeError as in other browsers.
            assert register("/missing/worker.js", "/missing/") == {"error": "TypeError"}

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
