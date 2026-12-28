#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Ladybird developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# A hidden tab that keeps a processor core busy is unloaded, also with the memory saver off, while a quiet hidden tab
# stays loaded. A busy tab that never finishes loading is unloaded too. A busy tab that has to stay loaded, such as one
# of webmail that may show notifications or one with unsaved input, is slowed down until the user sees it again.
# DUMANGO_TEST_BUSY_HIDDEN_TAB_SECONDS shortens the waits to seconds.

import argparse
import http.server
import json
import os
import runpy
import sys
import tempfile
import threading
import time
from pathlib import Path

helpers = runpy.run_path(str(Path(__file__).with_name("test-webdriver-delete-session.py")))
SECONDS_HIDDEN = 3


# When the busy page reported that it finished another piece of its work.
beats = []
server_stops = threading.Event()

BUSY_SCRIPT = b"<script>const c = new MessageChannel(); c.port1.onmessage = () => { const end = performance.now() + 40; while (performance.now() < end) {} fetch('/beat'); c.port2.postMessage(0); }; c.port2.postMessage(0);</script>"
BUSY_WORKER = b"<script>new Worker(URL.createObjectURL(new Blob([`const c = new MessageChannel(); c.port1.onmessage = () => { const end = performance.now() + 40; while (performance.now() < end) {} fetch('${location.origin}/beat'); c.port2.postMessage(0); }; c.port2.postMessage(0);`])));</script>"


class Pages(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path == "/beat":
            beats.append(time.monotonic())
            self.send_response(204)
            self.end_headers()
            return
        if self.path == "/never":
            server_stops.wait(120)
            return
        if self.path.startswith("/busy"):
            # A message channel isn't throttled like timers, so the page keeps a core busy while hidden.
            body = b"<!DOCTYPE html><title>Busy</title><input id=i>" + (BUSY_WORKER if "worker" in self.path else BUSY_SCRIPT)
            if "loading" in self.path:
                body += b"<img src=/never>"
        else:
            body = b"<!DOCTYPE html><title>Ruhig</title><p>Seite"
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *arguments):
        pass


def beats_per_second(seconds=3):
    start = time.monotonic()
    time.sleep(seconds)
    return sum(1 for beat in beats if beat >= start) / seconds


# Returns whether the hidden tab was unloaded, and how often per second it worked while hidden and once shown again.
def hide_tab(webdriver_binary, port, path, may_notify=False, types=False):
    environment = dict(os.environ, DUMANGO_TEST_BUSY_HIDDEN_TAB_SECONDS=str(SECONDS_HIDDEN))
    if not environment.get("DUMANGO_TEST_SHOW_WINDOWS"):
        environment["QT_QPA_PLATFORM"] = "offscreen"
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as directory:
        (Path(directory) / "config").mkdir()
        settings = {"firstRunComplete": True, "tabs": {"memorySaverMode": "off"}}
        (Path(directory) / "config/Settings.json").write_text(json.dumps(settings))
        process, webdriver_port = helpers["launch_webdriver"](webdriver_binary, "--profile-path", directory, env=environment)
        request = helpers["request"]
        try:
            capabilities = {"ladybird:headless": False, "ladybird:enableTestHooks": True}
            status, payload, raw = request(webdriver_port, "POST", "/session", {"capabilities": {"alwaysMatch": capabilities}})
            assert status == 200, raw
            session = payload["value"]["sessionId"]

            def command(method, path, body=None):
                status, payload, raw = request(webdriver_port, method, f"/session/{session}/{path}", body)
                assert status == 200, raw
                return payload["value"]

            command("POST", "timeouts", {"pageLoad": 3000})
            if "loading" in path:
                request(webdriver_port, "POST", f"/session/{session}/url", {"url": f"http://localhost:{port}{path}"})
            else:
                command("POST", "url", {"url": f"http://localhost:{port}{path}"})
            if types:
                element = list(command("POST", "element", {"using": "css selector", "value": "#i"}).values())[0]
                command("POST", f"element/{element}/value", {"text": "abc"})
            if may_notify:
                command("POST", "permissions", {"descriptor": {"name": "notifications"}, "state": "granted"})
            pinned = command("GET", "window")

            current = command("POST", "window/new", {"type": "tab"})["handle"]
            command("POST", "window", {"handle": current})
            # NB: The tab the user looks at shows another site, so that the hidden tab has a process to itself.
            command("POST", "url", {"url": f"http://127.0.0.1:{port}/ruhig"})

            deadline = time.monotonic() + SECONDS_HIDDEN * 3 + 20
            while time.monotonic() < deadline:
                if pinned not in command("GET", "window/handles"):
                    return True, 0, 0
                time.sleep(0.5)
            hidden = beats_per_second()
            command("POST", "window", {"handle": pinned})
            time.sleep(1.5)
            return False, hidden, beats_per_second()
        finally:
            request(webdriver_port, "DELETE", f"/session/{session}") if "session" in locals() else None
            process.terminate()
            process.wait()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("webdriver_binary")
    arguments = parser.parse_args()

    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Pages)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    port = server.server_address[1]
    try:
        assert hide_tab(arguments.webdriver_binary, port, "/busy")[0], "the busy hidden tab stayed loaded"
        assert hide_tab(arguments.webdriver_binary, port, "/busy-loading")[0], "the busy hidden tab that never finishes loading stayed loaded"
        assert not hide_tab(arguments.webdriver_binary, port, "/ruhig")[0], "a quiet hidden tab was unloaded"
        for path, options in (("/busy", {"may_notify": True}), ("/busy", {"types": True}), ("/busy-worker", {"may_notify": True})):
            unloaded, hidden, shown = hide_tab(arguments.webdriver_binary, port, path, **options)
            print(path, options, f"{hidden:.1f} per second while hidden, {shown:.1f} once shown")
            assert not unloaded, "a busy tab that has to stay loaded was unloaded"
            assert 0 < hidden < 4, "the busy hidden tab wasn't slowed down"
            assert shown > 10, "the tab stayed slow once the user saw it again"
        print("PASS")
    finally:
        server_stops.set()
        server.shutdown()


if __name__ == "__main__":
    sys.exit(main())
