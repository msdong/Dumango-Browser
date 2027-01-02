#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# An extension's background page starts with the browser, its own pages run at dumango-extension://<id>/ with the
# extension API in their realm, and messages, ports, the tabs API and injected scripts connect them with the content
# scripts in the tabs. Web pages load only the files the extension makes web accessible, and the extension's pages reach
# the hosts it has permission for without CORS, but run no inline scripts.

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
    "manifest_version": 2,
    "name": "Seitenerweiterung",
    "version": "1.0",
    "background": {"scripts": ["background.js"]},
    "browser_action": {"default_popup": "popup.html", "default_title": "Probe"},
    "options_ui": {"page": "options.html"},
    "content_scripts": [{"matches": ["http://localhost/match/*"], "js": ["content.js"], "run_at": "document_end"}],
    "web_accessible_resources": ["shared/*"],
    "permissions": ["storage", "tabs", "http://localhost/*"],
}

BACKGROUND = """
chrome.runtime.onMessage.addListener((message, sender, sendResponse) => {
    if (message.kind === "hello") {
        sendResponse({ reply: "pong", tabId: sender.tab ? sender.tab.id : null, url: sender.url });
        return;
    }
    if (message.kind === "later") {
        setTimeout(() => sendResponse({ reply: "später" }), 50);
        return true;
    }
    if (message.kind === "promise")
        return Promise.resolve({ reply: "versprochen" });
});
chrome.runtime.onConnect.addListener(port => {
    port.onMessage.addListener(message => port.postMessage({ echo: message.text, name: port.name }));
});
chrome.tabs.onUpdated.addListener((tabId, change, tab) => {
    if (change.status === "complete" && tab.url && tab.url.includes("/match/"))
        chrome.storage.local.set({ lastCompleted: tab.url });
});
window.backgroundReady = true;
"""

CONTENT = """
const root = document.documentElement;
chrome.runtime.sendMessage({ kind: "hello" }, response => {
    root.dataset.reply = response ? response.reply : "keine Antwort";
    root.dataset.tabId = String(response && response.tabId);
});
chrome.runtime.sendMessage({ kind: "later" }).then(response => { root.dataset.later = response.reply; });
chrome.runtime.sendMessage({ kind: "promise" }).then(response => { root.dataset.promise = response.reply; });
const port = chrome.runtime.connect({ name: "kanal" });
port.onMessage.addListener(message => { root.dataset.port = message.echo + "/" + message.name; });
port.postMessage({ text: "hallo" });
chrome.runtime.onMessage.addListener((message, sender, sendResponse) => {
    if (message.kind === "fromPage") sendResponse({ title: document.title });
});
"""

PAGE = "<!DOCTYPE html><meta charset=utf-8><title>Optionen</title><script src=options.js></script><script>window.inlineRan = true;</script>"
OPTIONS = "window.optionsReady = true;"
POPUP = "<!DOCTYPE html><meta charset=utf-8><title>Popup</title><p>Popup</p>"


def extension_archive():
    buffer = io.BytesIO()
    with zipfile.ZipFile(buffer, "w", zipfile.ZIP_DEFLATED) as archive:
        archive.writestr("manifest.json", json.dumps(MANIFEST))
        archive.writestr("background.js", BACKGROUND)
        archive.writestr("content.js", CONTENT)
        archive.writestr("options.html", PAGE)
        archive.writestr("options.js", OPTIONS)
        archive.writestr("popup.html", POPUP)
        archive.writestr("shared/data.json", json.dumps({"geteilt": True}))
        archive.writestr("private/data.json", json.dumps({"geheim": True}))
    return base64.b64encode(buffer.getvalue()).decode()


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path.startswith("/data"):
            body = b'{"vomServer": 1}'
            content_type = "application/json"
        else:
            body = b"<!DOCTYPE html><title>Webseite</title><p>Text</p>"
            content_type = "text/html"
        self.send_response(200)
        self.send_header("Content-Type", content_type)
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

            def script(source, *args):
                return call("POST", "execute/sync", {"script": source, "args": list(args)})

            def async_script(source, *args):
                return call("POST", "execute/async", {"script": source, "args": list(args)})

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
            installed = async_script(INSTALL, extension_archive())
            assert installed and "id" in installed, installed
            extension_id = installed["id"]
            base = f"dumango-extension://{extension_id}"

            # A content script messages the background page, which answers at once, later, or with a promise, and
            # talks back over a port.
            call("POST", "url", {"url": f"{origin}/match/seite"})
            STATE = "const d = document.documentElement.dataset; return [d.reply, d.later, d.promise, d.port, d.tabId];"
            state = wait_for(lambda: (s := script(STATE)) and all(s) and s, "messages from the background page")
            assert state[:4] == ["pong", "später", "versprochen", "hallo/kanal"], state
            assert state[4] not in ("null", "undefined"), state

            # The extension's own page has the API, its file, and none of its inline script.
            call("POST", "url", {"url": f"{base}/options.html"})
            wait_for(lambda: script("return window.optionsReady === true;"), "the options page")
            page = script("return { inline: window.inlineRan === true, api: typeof chrome.tabs.query, id: chrome.runtime.id, origin: location.origin };")
            assert page == {"inline": False, "api": "function", "id": extension_id, "origin": base}, page

            # The tabs API sees the tab with the web page, the background page saw it complete, and the page messages
            # the content script there, injects a script into it, and reaches the server without CORS.
            TABS = """
                const done = arguments[arguments.length - 1];
                (async () => {
                    const tabs = await chrome.tabs.query({ url: "http://localhost/match/*" });
                    const stored = await chrome.storage.local.get("lastCompleted");
                    const answer = tabs.length ? await chrome.tabs.sendMessage(tabs[0].id, { kind: "fromPage" }).catch(e => String(e)) : null;
                    const injected = tabs.length ? await chrome.tabs.executeScript(tabs[0].id, { code: "document.title" }).catch(e => String(e)) : null;
                    const server = await fetch(arguments[0] + "/data").then(r => r.json()).catch(e => String(e));
                    const background = await chrome.runtime.sendMessage({ kind: "hello" }).catch(e => ({ reply: String(e) }));
                    return { count: tabs.length, stored: stored.lastCompleted ?? null, answer, injected, server, background: background.reply };
                })().then(done, error => done(String(error)));
            """
            # NB: The web page stays open in a tab of its own while the extension's page runs in another.
            call("POST", "window/new", {"type": "tab"})
            handles = call("GET", "window/handles")
            call("POST", "window", {"handle": handles[0]})
            call("POST", "url", {"url": f"{origin}/match/seite"})
            wait_for(lambda: script("return document.documentElement.dataset.reply;"), "the content script again")
            call("POST", "window", {"handle": handles[-1]})
            call("POST", "url", {"url": f"{base}/options.html"})
            # NB: The new tab's page moves to the extension's process, which WebDriver follows a moment later.
            time.sleep(1)
            wait_for(lambda: script("return window.optionsReady === true;"), "the options page in a tab")
            result = async_script(TABS, origin)
            assert isinstance(result, dict), result
            assert result["count"] == 1, result
            assert result["stored"] and "/match/" in result["stored"], result
            assert result["answer"] == {"title": "Webseite"}, result
            assert result["injected"] == ["Webseite"], result
            assert result["server"] == {"vomServer": 1}, result
            assert result["background"] == "pong", result

            # A web page loads the files the extension shares, and not the others.
            call("POST", "url", {"url": f"{origin}/andere"})
            FETCH = """
                const done = arguments[arguments.length - 1];
                Promise.all([arguments[0] + "/shared/data.json", arguments[0] + "/private/data.json"].map(url =>
                    fetch(url).then(r => r.json()).catch(() => "verweigert"))).then(done);
            """
            files = async_script(FETCH, base)
            assert files == [{"geteilt": True}, "verweigert"], files

            print("PASS: the background page, the extension's pages and the tabs API work with the content scripts")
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
