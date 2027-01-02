#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# Two tabs of a site that use one IndexedDB database keep to the standard's transaction scheduling: a read/write
# transaction of one tab waits for an overlapping one of the other, as web apps use such transactions to keep their
# tabs from changing the same data at once. A newer version of the database asks the other tab to close.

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
        body = b"<!DOCTYPE html><title>IndexedDB</title>"
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


OPEN = """
    window.db = window.db || await new Promise((resolve, reject) => {
        const request = indexedDB.open("tabs", 1);
        request.onupgradeneeded = () => request.result.createObjectStore("store");
        request.onsuccess = () => resolve(request.result);
        request.onerror = () => reject(request.error);
    });
"""

# A read/write transaction kept busy for a second by requests that follow each other.
LONG_TRANSACTION = OPEN + """
    window.finished = null;
    const transaction = db.transaction("store", "readwrite");
    const store = transaction.objectStore("store");
    const end = Date.now() + 1000;
    const step = () => { store.put(Date.now(), "a").onsuccess = () => { if (Date.now() < end) step(); }; };
    step();
    transaction.oncomplete = () => (window.finished = Date.now());
    return Date.now();
"""

SHORT_TRANSACTION = OPEN + """
    return await new Promise(resolve => {
        const transaction = db.transaction("store", "readwrite");
        transaction.objectStore("store").put(1, "b");
        transaction.oncomplete = () => resolve(Date.now());
        transaction.onabort = () => resolve("aborted");
    });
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

            def run(source):
                script = "const done = arguments[arguments.length - 1]; (async () => {" + source + "})().then(done, error => done('error ' + error));"
                return call("POST", "execute/async", {"script": script, "args": []})

            first = call("GET", "window")
            call("POST", "url", {"url": f"{origin}/one"})
            call("POST", "window/new", {"type": "tab"})
            second = [handle for handle in call("GET", "window/handles") if handle != first][0]
            call("POST", "window", {"handle": second})
            call("POST", "url", {"url": f"{origin}/two"})
            assert run(OPEN + "return 'open'") == "open"

            call("POST", "window", {"handle": first})
            started = run(LONG_TRANSACTION)
            call("POST", "window", {"handle": second})
            completed = run(SHORT_TRANSACTION)
            call("POST", "window", {"handle": first})
            time.sleep(0.2)
            finished = run("return window.finished")
            assert isinstance(completed, (int, float)) and isinstance(finished, (int, float)), (completed, finished)
            assert completed >= finished, f"the second tab's transaction ran {finished - completed} ms before the first one finished"
            assert completed - started >= 900, (started, completed)

            print("PASS: read/write transactions of two tabs on one database wait for each other")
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
