#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# An extension installed in the settings runs its content scripts and styles in the pages it matches, in a world of its
# own that shares the page's DOM but none of its JavaScript, with chrome.storage; pages it does not match stay as they
# are, and an extension that is turned off runs nowhere.

import argparse
import base64
import http.server
import io
import json
import runpy
import subprocess
import tempfile
import threading
import time
import zipfile

from pathlib import Path

helpers = runpy.run_path(str(Path(__file__).with_name("test-webdriver-delete-session.py")))

MANIFEST = {
    "manifest_version": 3,
    "name": "Testerweiterung",
    "version": "1.0",
    "content_scripts": [
        {"matches": ["http://localhost/match/*"], "js": ["content.js"], "css": ["content.css"], "run_at": "document_end"}
    ],
    "permissions": ["storage"],
}

CONTENT_SCRIPT = """
window.extensionSecret = "geheim";
document.documentElement.dataset.extension = chrome.runtime.id ? "läuft" : "ohne id";
document.documentElement.dataset.pageGlobal = String(typeof window.pageGlobal);
chrome.storage.local.set({ zahl: 42 }).then(() => chrome.storage.local.get("zahl")).then(items => {
    document.documentElement.dataset.storage = String(items.zahl);
});
"""

CONTENT_STYLE = "p#target { color: rgb(0, 128, 0); }"


def extension_archive():
    buffer = io.BytesIO()
    with zipfile.ZipFile(buffer, "w", zipfile.ZIP_DEFLATED) as archive:
        archive.writestr("manifest.json", json.dumps(MANIFEST))
        archive.writestr("content.js", CONTENT_SCRIPT)
        archive.writestr("content.css", CONTENT_STYLE)
    return base64.b64encode(buffer.getvalue()).decode()


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        body = b"<!DOCTYPE html><title>Seite</title><script>window.pageGlobal = 1;</script><p id=target>Text</p>"
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


STATE = """
    const root = document.documentElement;
    return {
        extension: root.dataset.extension ?? null,
        pageGlobal: root.dataset.pageGlobal ?? null,
        storage: root.dataset.storage ?? null,
        secret: typeof window.extensionSecret,
        color: getComputedStyle(document.getElementById("target")).color,
    };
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

            def script(source):
                return call("POST", "execute/sync", {"script": source, "args": []})

            def wait_for(check, what):
                deadline = time.monotonic() + 10
                while time.monotonic() < deadline:
                    if check():
                        return
                    time.sleep(0.2)
                raise AssertionError(f"timed out waiting for {what}")

            call("POST", "url", {"url": "about:settings#general"})
            time.sleep(1)
            INSTALL = """
                const done = arguments[arguments.length - 1];
                document.addEventListener("WebUIMessage", event => {
                    if (event.detail.name === "extensionInstalled") done(event.detail.data);
                });
                ladybird.sendMessage("installExtension", { data: arguments[0] });
            """
            installed = call("POST", "execute/async", {"script": INSTALL, "args": [extension_archive()]})
            assert not installed or "error" not in installed, installed
            LIST = """
                const done = arguments[arguments.length - 1];
                document.addEventListener("WebUIMessage", event => {
                    if (event.detail.name === "extensions") done(event.detail.data);
                });
                ladybird.sendMessage("loadExtensions");
            """
            extensions = call("POST", "execute/async", {"script": LIST, "args": []})
            assert [extension["name"] for extension in extensions] == ["Testerweiterung"], extensions
            extension_id = extensions[0]["id"]

            # In a page it matches, the extension's script and style run; the page and the script see each other's DOM
            # changes but not each other's globals.
            call("POST", "url", {"url": f"{origin}/match/seite"})
            wait_for(lambda: script(STATE)["storage"] == "42", "chrome.storage")
            state = script(STATE)
            assert state == {
                "extension": "läuft",
                "pageGlobal": "undefined",
                "storage": "42",
                "secret": "undefined",
                "color": "rgb(0, 128, 0)",
            }, state

            # A page it does not match stays as it is.
            call("POST", "url", {"url": f"{origin}/andere/seite"})
            time.sleep(0.5)
            other = script(STATE)
            assert other["extension"] is None and other["color"] != "rgb(0, 128, 0)", other

            # Turned off, it runs nowhere.
            call("POST", "url", {"url": "about:settings#general"})
            time.sleep(1)
            script(f"ladybird.sendMessage('setExtensionEnabled', {{ id: '{extension_id}', enabled: false }})")
            time.sleep(0.5)
            call("POST", "url", {"url": f"{origin}/match/seite"})
            time.sleep(0.5)
            off = script(STATE)
            assert off["extension"] is None and off["color"] != "rgb(0, 128, 0)", off

            print("PASS: extensions run their content scripts in a world of their own, only where they match")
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
