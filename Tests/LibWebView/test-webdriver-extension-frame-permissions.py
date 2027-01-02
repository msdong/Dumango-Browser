#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# An extension injects scripts only into frames whose website it may access: permission for the tab's page does not
# reach an embedded page of another website, with allFrames or with that frame's id. activeTab grants the tab only after
# the user invokes the extension there, never because the tab is selected.

import argparse
import base64
import http.server
import io
import json
import os
import runpy
import subprocess
import tempfile
import threading
import time
import zipfile

from pathlib import Path

helpers = runpy.run_path(str(Path(__file__).with_name("test-webdriver-delete-session.py")))

HOSTS_MANIFEST = {
    "manifest_version": 2,
    "name": "Frame-Rechte",
    "version": "1.0",
    "options_ui": {"page": "options.html"},
    "permissions": ["tabs", "webNavigation", "http://localhost/*"],
}

ACTIVE_TAB_MANIFEST = {
    "manifest_version": 2,
    "name": "Aktiver Tab",
    "version": "1.0",
    "background": {"scripts": ["background.js"]},
    "browser_action": {"default_title": "Aufrufen"},
    "options_ui": {"page": "options.html"},
    "permissions": ["activeTab", "storage"],
}

# NB: The background page keeps trying the active tab. Only a success counts, and only the first is kept.
ACTIVE_TAB_BACKGROUND = """
async function tryActiveTab(reason) {
    const [tab] = await chrome.tabs.query({ active: true, lastFocusedWindow: true });
    if (!tab)
        return;
    try {
        const result = await chrome.tabs.executeScript(tab.id, { code: "document.title" });
        const stored = await chrome.storage.local.get("firstSuccess");
        if (!stored.firstSuccess)
            await chrome.storage.local.set({ firstSuccess: { title: result[0], at: Date.now(), reason } });
    } catch (error) {
    }
}
chrome.browserAction.onClicked.addListener(async () => {
    await chrome.storage.local.set({ pressedAt: Date.now() });
    await tryActiveTab("click");
});
setInterval(() => tryActiveTab("timer"), 200);
"""

PAGE = "<!DOCTYPE html><meta charset=utf-8><title>Optionen</title><script src=options.js></script>"
OPTIONS = "window.optionsReady = true;"


def archive(manifest, files):
    buffer = io.BytesIO()
    with zipfile.ZipFile(buffer, "w", zipfile.ZIP_DEFLATED) as zip_file:
        zip_file.writestr("manifest.json", json.dumps(manifest))
        for name, contents in files.items():
            zip_file.writestr(name, contents)
    return base64.b64encode(buffer.getvalue()).decode()


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        port = self.server.server_address[1]
        if self.path == "/frames":
            body = (
                "<!DOCTYPE html><title>Webseite</title>"
                f"<iframe src='http://127.0.0.1:{port}/inner'></iframe>"
                "<iframe src='/same'></iframe>"
            ).encode()
        elif self.path == "/inner":
            body = b"<!DOCTYPE html><title>Fremd</title><p>fremde Website</p>"
        else:
            body = b"<!DOCTYPE html><title>Eigen</title><p>eigene Website</p>"
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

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
        environment = os.environ.copy()
        environment.setdefault("QT_QPA_PLATFORM", "offscreen")
        process, port = helpers["launch_webdriver"](webdriver_binary, "--profile-path", directory, env=environment)
        session = None
        try:
            status, payload, raw = helpers["request"](
                port,
                "POST",
                "/session",
                {"capabilities": {"alwaysMatch": {"ladybird:headless": False, "ladybird:enableTestHooks": True}}},
            )
            assert status == 200, raw
            session = payload["value"]["sessionId"]

            def call(method, path, body=None):
                status, payload, raw = helpers["request"](port, method, f"/session/{session}/{path}", body)
                assert status == 200, raw
                return payload["value"]

            def script(source, *args):
                return call("POST", "execute/sync", {"script": source, "args": list(args)})

            def async_script(source, *args):
                return call("POST", "execute/async", {"script": source, "args": list(args)})

            def ui(**arguments):
                return call("POST", "ladybird/browser-ui-command", {"command": "extension-buttons", **arguments})

            def wait_for(check, what, timeout=15):
                deadline = time.monotonic() + timeout
                last = None
                while time.monotonic() < deadline:
                    last = check()
                    if last:
                        return last
                    time.sleep(0.2)
                raise AssertionError(f"timed out waiting for {what}: {last}")

            call("POST", "url", {"url": "about:settings#general"})
            time.sleep(1)
            INSTALL = """
                const done = arguments[arguments.length - 1];
                document.addEventListener("WebUIMessage", event => {
                    if (event.detail.name === "extensionInstalled") done(event.detail.data);
                });
                ladybird.sendMessage("installExtension", { data: arguments[0] });
            """
            hosts_id = async_script(INSTALL, archive(HOSTS_MANIFEST, {"options.html": PAGE, "options.js": OPTIONS}))["id"]
            call("POST", "url", {"url": "about:settings#general"})
            time.sleep(1)
            active_tab_id = async_script(INSTALL, archive(ACTIVE_TAB_MANIFEST, {"background.js": ACTIVE_TAB_BACKGROUND, "options.html": PAGE, "options.js": OPTIONS}))["id"]

            # The page with both frames is the active tab for a while, and activeTab grants nothing for that.
            call("POST", "url", {"url": f"{origin}/frames"})
            wait_for(lambda: script("return document.readyState === 'complete' && window.frames.length === 2;"), "the page with its frames")
            time.sleep(2)

            # Invoking the extension grants it the tab.
            assert ui(press=active_tab_id) is not None

            # The extension with host permission works from its own page in another tab.
            new_tab = call("POST", "window/new", {"type": "tab"})
            call("POST", "window", {"handle": new_tab["handle"]})
            call("POST", "url", {"url": f"dumango-extension://{hosts_id}/options.html"})
            time.sleep(1)
            wait_for(lambda: script("return window.optionsReady === true;"), "the options page")
            INJECT = """
                const done = arguments[arguments.length - 1];
                (async () => {
                    // NB: The browser learns of the new tab's layout a moment after WebDriver opened it.
                    let tab;
                    for (let attempt = 0; !tab && attempt < 50; ++attempt) {
                        [tab] = await chrome.tabs.query({ url: "http://localhost/frames" });
                        if (!tab)
                            await new Promise(resolve => setTimeout(resolve, 100));
                    }
                    const all = await chrome.tabs.executeScript(tab.id, { allFrames: true, code: "location.hostname" }).catch(e => String(e));
                    const frames = await chrome.webNavigation.getAllFrames({ tabId: tab.id });
                    const foreign = frames.find(frame => frame.parentFrameId !== -1 && frame.url.includes("/inner"));
                    const own = frames.find(frame => frame.parentFrameId !== -1 && frame.url.includes("/same"));
                    const intoForeign = foreign
                        ? await chrome.tabs.executeScript(tab.id, { frameId: foreign.frameId, code: "location.hostname" }).then(r => "lief: " + JSON.stringify(r), e => "verweigert")
                        : "kein fremder Frame";
                    const intoOwn = own
                        ? await chrome.tabs.executeScript(tab.id, { frameId: own.frameId, code: "location.hostname" }).catch(e => String(e))
                        : "kein eigener Frame";
                    return { all, intoForeign, intoOwn, frames: frames.length };
                })().then(done, error => done(String(error)));
            """
            result = async_script(INJECT)
            assert isinstance(result, dict), result
            assert result["frames"] == 3, result
            assert sorted(result["all"]) == ["localhost", "localhost"], result
            assert result["intoForeign"] == "verweigert", result
            assert result["intoOwn"] == ["localhost"], result

            # The activeTab extension reached the tab only after it was invoked there.
            call("POST", "url", {"url": f"dumango-extension://{active_tab_id}/options.html"})
            time.sleep(1)
            wait_for(lambda: script("return window.optionsReady === true;"), "the options page of the activeTab extension")
            STORED = """
                const done = arguments[arguments.length - 1];
                chrome.storage.local.get(["firstSuccess", "pressedAt"]).then(done, error => done(String(error)));
            """
            stored = wait_for(lambda: (value := async_script(STORED)) and value.get("firstSuccess") and value, "the activeTab extension to reach the tab")
            assert stored["firstSuccess"]["title"] == "Webseite", stored
            assert stored["pressedAt"] and stored["firstSuccess"]["at"] >= stored["pressedAt"], stored

            print("PASS: extensions reach only the frames they may access, and activeTab needs the user to invoke them")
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
