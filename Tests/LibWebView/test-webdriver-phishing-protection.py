#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# A page that a list of the protection from phishing names is not loaded: the tab shows a warning in its place, from which
# the user goes back to safety, or opens the page anyway until the browser quits. Other pages load as before.

import argparse
import base64
import hashlib
import http.server
import json
import os
import runpy
import subprocess
import tempfile
import threading
import time
import urllib.parse

from pathlib import Path

helpers = runpy.run_path(str(Path(__file__).with_name("test-webdriver-delete-session.py")))


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        # A stand-in for the hashes.search method of Google Safe Browsing, which knows /evil/ of localhost.
        if self.path.startswith("/v5/hashes:search"):
            query = urllib.parse.parse_qs(urllib.parse.urlparse(self.path).query)
            # The key comes in a header, never in the URL.
            Handler.api_keys.append(self.headers.get("X-Goog-Api-Key"))
            assert "key" not in query, self.path
            evil = hashlib.sha256(b"localhost/evil/").digest()
            Handler.asked_prefixes.extend(query.get("hashPrefixes", []))
            full_hashes = []
            if base64.b64encode(evil[:4]).decode() in query.get("hashPrefixes", []):
                full_hashes.append({"fullHash": base64.b64encode(evil).decode(), "fullHashDetails": [{"threatType": "SOCIAL_ENGINEERING"}]})
            body = json.dumps({"fullHashes": full_hashes, "cacheDuration": "300s"}).encode()
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return

        Handler.requested_paths.append(self.path)
        if self.path.startswith("/redirect-to-phish"):
            self.send_response(302)
            self.send_header("Location", "/phish/redirected.php")
            self.send_header("Content-Length", "0")
            self.end_headers()
            return

        title = "Phish" if self.path.startswith("/phish") else "Harmless"
        body = f"<!DOCTYPE html><title>{title}</title><p>{title}</p>".encode()
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass

    asked_prefixes = []
    api_keys = []
    requested_paths = []


def run_test(webdriver_binary):
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    origin = f"http://localhost:{server.server_address[1]}"

    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as directory:
        config = Path(directory) / "config"
        config.mkdir()
        # NB: The test brings its own list, so the browser downloads none.
        (config / "Settings.json").write_text(json.dumps({"firstRunComplete": True, "backgroundNetworking": {"enabled": False}}))
        lists = Path(directory) / "data" / "SafeBrowsing"
        lists.mkdir(parents=True)
        (lists / "openphish.txt").write_text(f"{origin}/phish/login.php\n{origin}/phish/redirected.php\n")
        # A host the user reported before is blocked as well.
        (lists / "State.json").write_text(json.dumps({"enabled": True, "reportedHosts": ["127.0.0.1"]}))

        environment = dict(os.environ, LADYBIRD_GOOGLE_SAFE_BROWSING_ENDPOINT=f"http://127.0.0.1:{server.server_address[1]}/v5/hashes:search", LADYBIRD_NO_SAFE_BROWSING_SNAPSHOT="1")
        process, port = helpers["launch_webdriver"](webdriver_binary, "--headless", "--profile-path", directory, env=environment)
        session = None
        try:
            session = helpers["create_session"](port)

            def call(method, path, body=None):
                status, payload, raw = helpers["request"](port, method, f"/session/{session}/{path}", body)
                assert status == 200, raw
                return payload["value"]

            def script(source, *args):
                return call("POST", "execute/sync", {"script": source, "args": list(args)})

            def wait_for(check, what):
                deadline = time.monotonic() + 20
                while time.monotonic() < deadline:
                    try:
                        if check():
                            return
                    except AssertionError:
                        pass
                    time.sleep(0.1)
                raise AssertionError(f"Timed out waiting for {what}")

            call("POST", "url", {"url": f"{origin}/start"})
            assert call("GET", "title") == "Harmless"

            # A link to the listed page leads to the warning instead.
            script(f"location.href = '{origin}/phish/login.php';")
            wait_for(lambda: call("GET", "url") == "about:phishing", "the warning")
            wait_for(lambda: not script("return document.getElementById('warning').hidden;"), "the warning to show")
            title = script("return document.getElementById('title').textContent;")
            assert "Phishing" in title and "localhost" in title, title
            assert "OpenPhish" in script("return document.getElementById('source').textContent;")

            # Going back to safety returns to the page before.
            script("document.getElementById('go-back').click();")
            wait_for(lambda: call("GET", "url") == f"{origin}/start", "going back")

            # A page that redirects to a listed one leads to the warning too, before the listed page loads.
            call("POST", "url", {"url": f"{origin}/redirect-to-phish"})
            wait_for(lambda: call("GET", "url") == "about:phishing", "the warning after a redirect")
            assert "/phish/redirected.php" not in Handler.requested_paths, "the listed page was fetched"
            wait_for(lambda: not script("return document.getElementById('warning').hidden;"), "the warning after a redirect to show")
            script("document.getElementById('go-back').click();")
            wait_for(lambda: call("GET", "url") == f"{origin}/start", "going back after the redirect")

            # Opening it anyway loads it, until the browser quits.
            call("POST", "url", {"url": f"{origin}/phish/login.php"})
            wait_for(lambda: call("GET", "url") == "about:phishing", "the warning again")
            wait_for(lambda: not script("return document.getElementById('warning').hidden;"), "the warning to show again")
            script("document.getElementById('open-anyway').click();")
            wait_for(lambda: call("GET", "title") == "Phish", "the page opened anyway")

            # Other pages of the host load as before.
            call("POST", "url", {"url": f"{origin}/phish/other.php"})
            assert call("GET", "title") == "Phish"

            # The reported host is blocked with a warning that says so.
            reported = f"http://127.0.0.1:{server.server_address[1]}/start"
            call("POST", "url", {"url": reported})
            wait_for(lambda: call("GET", "url") == "about:phishing", "the warning for the reported host")
            wait_for(lambda: "gemeldet" in script("return document.getElementById('title').textContent;"), "the reported warning")

            # The settings show the lists and take the report back.
            call("POST", "url", {"url": "about:settings#reportedPhishing"})
            wait_for(lambda: script("return document.getElementById('safe-browsing-status').textContent;") == "2 gefährliche Adressen", "the list status")
            wait_for(lambda: script("return !!document.querySelector('#reported-phishing-list [data-host=\"127.0.0.1\"] button');"), "the reported host")
            script("document.querySelector('#reported-phishing-list [data-host=\"127.0.0.1\"] button').click();")
            wait_for(lambda: json.loads((lists / "State.json").read_text())["reportedHosts"] == [], "the report to be taken back")
            call("POST", "url", {"url": reported})
            assert call("GET", "title") == "Harmless"

            # With a key, Google Safe Browsing is asked about 4-byte prefixes only, and its answer blocks the page.
            call("POST", "url", {"url": "about:settings#privacy"})
            wait_for(lambda: script("return !!document.getElementById('google-safe-browsing-key');"), "the settings")
            # A key with characters no API key has is turned away.
            script("ladybird.sendMessage('setGoogleSafeBrowsingKey', 'bad key\\r\\nX: y');")
            wait_for(lambda: script("return document.getElementById('google-safe-browsing-key-state').classList.contains('failure');"), "the rejected key")
            script("const field = document.getElementById('google-safe-browsing-key'); field.value = 'test-key'; field.dispatchEvent(new Event('input')); document.getElementById('google-safe-browsing-save').click();")
            wait_for(lambda: script("return document.getElementById('google-safe-browsing-key-state').textContent;").startswith("Schlüssel aktiv"), "the stored key")
            # The page knows only that a key is there: the field is empty and hidden, and the key is nowhere in the page.
            assert script("return document.getElementById('google-safe-browsing-editor').hidden && document.getElementById('google-safe-browsing-key').value === '';")
            assert "test-key" not in script("return document.documentElement.outerHTML;")
            call("POST", "url", {"url": f"{origin}/evil/page.html"})
            wait_for(lambda: call("GET", "url") == "about:phishing", "the warning from Google Safe Browsing")
            wait_for(lambda: "Google Safe Browsing" in script("return document.getElementById('source')?.textContent ?? '';"), "the source")
            assert Handler.asked_prefixes and all(len(base64.b64decode(prefix)) == 4 for prefix in Handler.asked_prefixes), Handler.asked_prefixes
            assert Handler.api_keys and all(key == "test-key" for key in Handler.api_keys), Handler.api_keys

            print("PASS: listed pages are blocked with a warning, and can be opened anyway")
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
