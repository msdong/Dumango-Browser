#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# Scriptlets of `##+js(...)` rules run before the page's own scripts, without adding globals, and cosmetic rules that
# CSS cannot express hide and remove what they match. A browser started by WebDriver loads its rules at once.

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

PAGE = b"""<!DOCTYPE html>
<html><head><script>
    const results = {};
    window.testConfig = { adblock: true };
    results.set = window.testConfig.adblock;
    try {
        window.blockMe;
        results.aopr = "read";
    } catch (e) {
        results.aopr = "aborted";
    }
    results.noGlobals = typeof setConstant === "undefined" && typeof dumangoSafe === "undefined"
        && typeof dumangoProcedural === "undefined";
    window.results = results;
</script></head>
<body>
    <div class="box" id="ad">Anzeige: Jetzt kaufen</div>
    <div class="box" id="news">Nachrichten</div>
    <div class="sponsor" id="sponsor">Gesponsert</div>
</body></html>
"""

FILTERS = "\n".join(
    [
        "127.0.0.1##+js(set, testConfig.adblock, false)",
        "127.0.0.1##+js(aopr, blockMe)",
        "127.0.0.1##div.box:has-text(Anzeige)",
        "127.0.0.1##.sponsor:remove()",
    ]
)


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Content-Length", str(len(PAGE)))
        self.end_headers()
        self.wfile.write(PAGE)

    def log_message(self, *args):
        pass


def run_test(webdriver_binary):
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    page_url = f"http://127.0.0.1:{server.server_address[1]}/"

    with tempfile.TemporaryDirectory() as directory:
        config = Path(directory) / "config"
        config.mkdir()
        (config / "Settings.json").write_text(json.dumps({"contentBlockers": {"enabled": True, "customFilters": FILTERS}}))
        process, port = helpers["launch_webdriver"](webdriver_binary, "--headless", "--profile-path", directory)
        session = None
        try:
            session = helpers["create_session"](port)

            def command(path, body):
                status, payload, raw = helpers["request"](port, "POST", f"/session/{session}/{path}", body)
                assert status == 200, raw
                return payload["value"]

            def script(source, *args):
                return command("execute/sync", {"script": source, "args": list(args)})

            def wait_for(source, what):
                deadline = time.monotonic() + 20
                while time.monotonic() < deadline:
                    if script(source):
                        return
                    time.sleep(0.1)
                raise AssertionError(f"Timed out waiting for {what}")

            command("url", {"url": page_url})
            wait_for("return document.readyState === 'complete' && !!window.results;", "the page")

            results = script("return window.results;")
            assert results["set"] is False, results
            assert results["aopr"] == "aborted", results
            assert results["noGlobals"] is True, results

            wait_for("return !document.getElementById('sponsor');", "the removed element")
            wait_for("return getComputedStyle(document.getElementById('ad')).display === 'none';", "the hidden element")
            assert script("return getComputedStyle(document.getElementById('news')).display !== 'none';")
            print("PASS: scriptlets and procedural cosmetic rules apply to the page")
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


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("webdriver_binary")
    args = parser.parse_args()
    run_test(args.webdriver_binary)


if __name__ == "__main__":
    main()
