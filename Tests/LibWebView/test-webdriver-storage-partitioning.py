#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# A site that other sites embed keeps its storage apart for each of them: what it stores in a frame on one site, it
# does not find on its own pages or in a frame on another site, and finds again in a frame on the same site, also after
# a restart. Nor do its pages and frames on other sites hear each other over a BroadcastChannel.

import argparse, http.server, json, runpy, tempfile, threading, time
from pathlib import Path

h = runpy.run_path(str(Path(__file__).with_name("test-webdriver-delete-session.py")))


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path.startswith("/embed"):
            frame = self.path.split("=", 1)[1]
            body = f'<!doctype html><title>t</title><iframe id="f" src="{frame}"></iframe>'.encode()
        else:
            body = b"<!doctype html><title>t</title>"
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
threading.Thread(target=server.serve_forever, daemon=True).start()
port = server.server_address[1]
# NB: localhost and 127.0.0.1 are different sites, and so is the third one, a subdomain of localhost.
first_site = f"http://localhost:{port}"
second_site = f"http://second.localhost:{port}"
embedded = f"http://127.0.0.1:{port}/frame"
profile = tempfile.mkdtemp()
config = Path(profile) / "config"
config.mkdir()
(config / "Settings.json").write_text(json.dumps({"firstRunComplete": True}))
webdriver = argparse.ArgumentParser().parse_known_args()[1][0]

READ_AND_WRITE = """const done = arguments[arguments.length - 1], value = arguments[0];
const out = { local: localStorage.getItem("k") };
const request = indexedDB.open("d", 1);
request.onupgradeneeded = () => request.result.createObjectStore("s");
request.onsuccess = () => {
    const db = request.result;
    const transaction = db.transaction("s", "readwrite");
    transaction.objectStore("s").get("k").onsuccess = event => { out.idb = event.target.result ?? null; };
    if (value) {
        localStorage.setItem("k", value);
        transaction.objectStore("s").put(value, "k");
    }
    transaction.oncomplete = () => { db.close(); done(out); };
};
request.onerror = () => done("error " + request.error);"""


def session():
    process, driver_port = h["launch_webdriver"](webdriver, "--headless", "--profile-path", profile)
    sid = h["request"](driver_port, "POST", "/session", {"capabilities": {"alwaysMatch": {"ladybird:headless": True}}})[1]["value"]["sessionId"]

    def call(method, path, body=None):
        return h["request"](driver_port, method, f"/session/{sid}/{path}", body)[1].get("value")

    def in_frame(top, value=None):
        call("POST", "url", {"url": f"{top}/embed?f={embedded}"})
        time.sleep(0.5)
        call("POST", "frame", {"id": 0})
        result = call("POST", "execute/async", {"script": READ_AND_WRITE, "args": [value]})
        call("POST", "frame/parent", {})
        return result

    def on_its_own(value=None):
        call("POST", "url", {"url": embedded})
        return call("POST", "execute/async", {"script": READ_AND_WRITE, "args": [value]})

    def broadcast_reaches_own_page(from_frame_of):
        listen = "window.heard = []; new BroadcastChannel('kanal').onmessage = event => window.heard.push(event.data);"
        call("POST", "url", {"url": embedded})
        call("POST", "execute/sync", {"script": listen, "args": []})
        listener = call("GET", "window")
        call("POST", "window/new", {"type": "tab"})
        other = [handle for handle in call("GET", "window/handles") if handle != listener][-1]
        call("POST", "window", {"handle": other})
        if from_frame_of:
            call("POST", "url", {"url": f"{from_frame_of}/embed?f={embedded}"})
            time.sleep(0.5)
            call("POST", "frame", {"id": 0})
        else:
            call("POST", "url", {"url": embedded})
        call("POST", "execute/sync", {"script": "new BroadcastChannel('kanal').postMessage('hallo');", "args": []})
        time.sleep(1)
        call("DELETE", "window")
        call("POST", "window", {"handle": listener})
        return call("POST", "execute/sync", {"script": "return window.heard;", "args": []}) == ["hallo"]

    def close():
        time.sleep(1.5)
        h["request"](driver_port, "DELETE", f"/session/{sid}")
        process.terminate()
        process.wait()

    return in_frame, on_its_own, broadcast_reaches_own_page, close


in_frame, on_its_own, broadcast_reaches_own_page, close = session()
assert broadcast_reaches_own_page(None), "a BroadcastChannel did not reach another page of the same site"
assert not broadcast_reaches_own_page(first_site), "a BroadcastChannel reached the site's own page from a frame on another site"
assert in_frame(first_site, "im Rahmen") == {"local": None, "idb": None}
assert on_its_own("eigen") == {"local": None, "idb": None}, "the frame's storage reached the site's own pages"
assert in_frame(second_site) == {"local": None, "idb": None}, "the frame's storage reached a frame on another site"
assert in_frame(first_site) == {"local": "im Rahmen", "idb": "im Rahmen"}
close()

in_frame, on_its_own, broadcast_reaches_own_page, close = session()
assert in_frame(first_site) == {"local": "im Rahmen", "idb": "im Rahmen"}, "the partition was lost in a restart"
assert on_its_own() == {"local": "eigen", "idb": "eigen"}
close()
print("PASS: an embedded site keeps its storage apart for each site that embeds it")
