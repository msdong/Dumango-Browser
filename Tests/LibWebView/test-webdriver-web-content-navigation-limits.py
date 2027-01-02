#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# A website cannot open the browser's own pages, such as the settings, nor a page held in a data: URL in a tab, neither
# by navigating, nor by a link, nor in a new window. Pictures and plain text in a data: URL open, and the browser opens
# all of them itself.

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

PAGE = b"""<!DOCTYPE html><title>Start</title>
<a id="settings" href="about:settings#privacy">Einstellungen</a>
<a id="data" href="data:text/html,<title>Falsch</title>">Daten</a>
<a id="page" href="/page">Seite</a>"""


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(PAGE)))
        self.end_headers()
        self.wfile.write(PAGE)

    def log_message(self, *args):
        pass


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
            status, payload, raw = helpers["request"](port, "POST", "/session", {"capabilities": {"alwaysMatch": {"ladybird:headless": True}}})
            assert status == 200, raw
            session = payload["value"]["sessionId"]

            def call(method, path, body=None):
                status, payload, raw = helpers["request"](port, method, f"/session/{session}/{path}", body)
                assert status == 200, raw
                return payload["value"]

            def script(source):
                return call("POST", "execute/sync", {"script": source, "args": []})

            def start():
                call("POST", "url", {"url": f"{origin}/"})
                assert call("GET", "url").startswith(origin), call("GET", "url")

            def stays(source, what):
                start()
                script(source)
                time.sleep(1)
                url = call("GET", "url")
                assert url.startswith(origin), f"{what}: {url}"
                handles = call("GET", "window/handles")
                for handle in handles[1:]:
                    call("POST", "window", {"handle": handle})
                    url = call("GET", "url")
                    assert not url.startswith("about:settings") and not url.startswith("data:text/html"), f"{what}, new window: {url}"
                    call("DELETE", "window")
                call("POST", "window", {"handle": handles[0]})

            stays("location.href = 'about:settings?site=x#clearBrowsingData';", "location to the settings")
            stays("document.getElementById('settings').click();", "link to the settings")
            stays("window.open('about:settings');", "new window with the settings")
            stays("location.href = 'data:text/html,<title>Falsch</title>';", "location to a data: page")
            stays("document.getElementById('data').click();", "link to a data: page")
            stays("window.open('data:text/html,<title>Falsch</title>');", "new window with a data: page")

            # Nor does the user's click that opens a link in a new tab open what the link cannot open in its own.
            def open_in_new_tab(link, button, control):
                element = call("POST", "element", {"using": "css selector", "value": f"#{link}"})
                pointer = {
                    "type": "pointer",
                    "id": "mouse",
                    "parameters": {"pointerType": "mouse"},
                    "actions": [
                        {"type": "pointerMove", "duration": 0, "origin": element, "x": 0, "y": 0},
                        {"type": "pause"},
                        {"type": "pointerDown", "button": button},
                        {"type": "pointerUp", "button": button},
                    ],
                }
                keys = {
                    "type": "key",
                    "id": "keyboard",
                    "actions": [
                        {"type": "pause"},
                        {"type": "keyDown", "value": "\ue009"},
                        {"type": "pause"},
                        {"type": "pause"},
                        {"type": "keyUp", "value": "\ue009"},
                    ],
                }
                call("POST", "actions", {"actions": [keys, pointer] if control else [pointer]})
                call("DELETE", "actions")
                time.sleep(1)
                assert call("GET", "url").startswith(origin), call("GET", "url")
                return call("GET", "window/handles")

            for button, control in ((1, False), (0, True)):
                how = "control and a click" if control else "a middle click"
                start()
                first = call("GET", "window")
                for link in ("settings", "data"):
                    handles = open_in_new_tab(link, button, control)
                    assert handles == [first], f"{how} on the {link} link opened a tab: {handles}"
                handles = open_in_new_tab("page", button, control)
                assert len(handles) == 2, f"{how} on a link to a page opened no tab: {handles}"
                call("POST", "window", {"handle": next(handle for handle in handles if handle != first)})
                call("DELETE", "window")
                call("POST", "window", {"handle": first})

            # A click on such a link returns at once, as the refused navigation ends, rather than when the load times out.
            call("POST", "timeouts", {"pageLoad": 60000})
            for link in ("settings", "data"):
                start()
                element = call("POST", "element", {"using": "css selector", "value": f"#{link}"})
                began = time.monotonic()
                call("POST", f"element/{list(element.values())[0]}/click", {})
                assert time.monotonic() - began < 10, f"the click on the {link} link waited for the load to time out"
                assert call("GET", "url").startswith(origin), call("GET", "url")

            # Plain text in a data: URL opens.
            start()
            script("location.href = 'data:text/plain,Hallo';")
            time.sleep(1)
            assert call("GET", "url").startswith("data:text/plain"), call("GET", "url")

            # The browser itself still opens both.
            call("POST", "url", {"url": "data:text/html,<title>Selbst</title>"})
            assert call("GET", "title") == "Selbst", call("GET", "title")
            call("POST", "url", {"url": "about:settings"})
            assert call("GET", "url").startswith("about:settings"), call("GET", "url")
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
    print("PASS: websites cannot open the browser's own pages or data: pages in a tab")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("webdriver_binary")
    run_test(parser.parse_args().webdriver_binary)
