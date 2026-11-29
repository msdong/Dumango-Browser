#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# The profile keeps each request and response of a cache as an entry of its own, which is written once: after a
# restart a cache has what it had, a removed response stays removed, and a cache that an earlier version kept whole is
# still there and is kept in entries once it changes.

import argparse, base64, http.server, json, runpy, sqlite3, struct, tempfile, threading, time
from pathlib import Path

h = runpy.run_path(str(Path(__file__).with_name("test-webdriver-delete-session.py")))


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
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
origin = f"http://localhost:{server.server_address[1]}"
profile = tempfile.mkdtemp()
config = Path(profile) / "config"
config.mkdir()
(config / "Settings.json").write_text(json.dumps({"firstRunComplete": True}))
webdriver = argparse.ArgumentParser().parse_known_args()[1][0]


def run(script):
    process, port = h["launch_webdriver"](webdriver, "--headless", "--profile-path", profile)
    session = h["request"](port, "POST", "/session", {"capabilities": {"alwaysMatch": {"ladybird:headless": True}}})[1]["value"]["sessionId"]
    h["request"](port, "POST", f"/session/{session}/url", {"url": origin + "/"})
    result = h["request"](port, "POST", f"/session/{session}/execute/async", {"script": script, "args": []})[1].get("value")
    # NB: Changed caches reach the profile shortly after.
    time.sleep(1.5)
    h["request"](port, "DELETE", f"/session/{session}")
    process.terminate()
    process.wait()
    return result


def stored_keys():
    database = sqlite3.connect(next(Path(profile).rglob("Ladybird.db")))
    rows = database.execute("SELECT bottle_key FROM WebStorage WHERE storage_endpoint = 0").fetchall()
    database.close()
    return [row[0] for row in rows]


def kinds(keys):
    return {
        "manifests": sorted(key[1:] for key in keys if key.startswith("\x1d")),
        "entries": sum(1 for key in keys if key.startswith("\x1e")),
        "whole": sorted(key for key in keys if not key.startswith(("\x1d", "\x1e"))),
    }


written = run("""const done = arguments[0];
caches.open("v1").then(cache => Promise.all(["a", "b", "c"].map(n => cache.put("/" + n, new Response("Inhalt " + n)))))
    .then(() => done("ok"), error => done("error " + error))""")
assert written == "ok", written
assert kinds(stored_keys()) == {"manifests": ["v1"], "entries": 3, "whole": []}, kinds(stored_keys())

changed = run("""const done = arguments[0];
(async () => {
    const cache = await caches.open("v1");
    const before = [];
    for (const request of await cache.keys())
        before.push(new URL(request.url).pathname + "=" + await (await cache.match(request)).text());
    await cache.delete("/b");
    await cache.put("/d", new Response("Inhalt d"));
    return before.sort();
})().then(done, error => done("error " + error))""")
assert changed == ["/a=Inhalt a", "/b=Inhalt b", "/c=Inhalt c"], changed
assert kinds(stored_keys()) == {"manifests": ["v1"], "entries": 3, "whole": []}, kinds(stored_keys())


# A cache the way an earlier version kept it: all its requests and responses in one entry.
def field(data):
    return struct.pack("<I", len(data)) + data


def whole_cache(items):
    out = struct.pack("<II", 1, len(items))
    for path, body in items:
        url = (origin + path).encode()
        out += field(url) + field(b"GET") + struct.pack("<I", 0)
        out += struct.pack("<BH", 0, 200) + field(b"OK") + struct.pack("<I", 1) + field(url)
        out += struct.pack("<I", 1) + field(b"content-type") + field(b"text/plain")
        out += field(body)
    return base64.b64encode(out).decode()


database = sqlite3.connect(next(Path(profile).rglob("Ladybird.db")))
storage_key = database.execute("SELECT storage_key FROM WebStorage WHERE storage_endpoint = 0 LIMIT 1").fetchone()[0]
database.execute("INSERT INTO WebStorage VALUES (0, ?, 'alt', ?, 0)", (storage_key, whole_cache([("/alt", b"aus der alten Version")])))
database.commit()
database.close()

migrated = run("""const done = arguments[0];
(async () => {
    const out = {};
    for (const name of ["v1", "alt"]) {
        const cache = await caches.open(name);
        out[name] = [];
        for (const request of await cache.keys())
            out[name].push(new URL(request.url).pathname + "=" + await (await cache.match(request)).text());
        out[name].sort();
    }
    await (await caches.open("alt")).put("/neu", new Response("neu"));
    return out;
})().then(done, error => done("error " + error))""")
assert migrated == {"v1": ["/a=Inhalt a", "/c=Inhalt c", "/d=Inhalt d"], "alt": ["/alt=aus der alten Version"]}, migrated
assert kinds(stored_keys()) == {"manifests": ["alt", "v1"], "entries": 5, "whole": []}, kinds(stored_keys())

print("PASS: caches are kept in entries, and a cache kept whole moves to entries once it changes")
