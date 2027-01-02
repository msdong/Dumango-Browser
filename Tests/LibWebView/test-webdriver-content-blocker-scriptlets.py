#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# Scriptlets of `##+js(...)` rules run before the page's own scripts, without adding globals, and cosmetic rules that
# CSS cannot express hide and remove what they match. `$redirect` rules load a stand-in, and scriptlets that only trusted
# lists may use do nothing from the user's own rules. `$removeparam` rules take tracking parameters out of navigations and
# no-cors requests. A browser started by WebDriver loads its rules at once.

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
    window.trustedTarget = "original";
    results.trusted = window.trustedTarget;
    window.results = results;
    // Rules for a path look for what they match in the whole page at once, not below each of its elements.
    results.searchesBelowElements = 0;
    const nativeSearch = Element.prototype.querySelectorAll;
    Element.prototype.querySelectorAll = function(...args) {
        ++results.searchesBelowElements;
        return nativeSearch.apply(this, args);
    };
    fetch("/data.json").then(response => response.json()).then(data => { results.json = data; });
</script>
<img src="/pixel.gif?utm_source=img&size=1">
<script src="/ad.js" onload="results.adScript = window.adLoaded === true ? 'real' : 'stand-in'" onerror="results.adScript = 'blocked'"></script>
</head>
<body>
    <div class="box" id="ad">Anzeige: Jetzt kaufen</div>
    <div class="box" id="news">Nachrichten</div>
    <div class="sponsor" id="sponsor">Gesponsert</div>
    <div class="feed"><p class="path" id="pathMatches">Werbung</p><p class="other" id="pathDiffers">Text</p></div>
    <div class="feed"><p class="upward" id="pathUpward" title="ad">Werbung</p></div>
</body></html>
"""

FILTERS = "\n".join(
    [
        "127.0.0.1##+js(set, testConfig.adblock, false)",
        "127.0.0.1##+js(aopr, blockMe)",
        "127.0.0.1##div.box:has-text(Anzeige)",
        "127.0.0.1##.sponsor:remove()",
        "127.0.0.1##:matches-path(/^\\/(\\?.*)?$/) .feed p.path",
        "127.0.0.1##:matches-path(/elsewhere) .feed p.other",
        "127.0.0.1##:matches-path(/^\\/(\\?.*)?$/) .feed p:matches-attr(title=ad):style(opacity: 0.5)",
        "||127.0.0.1^*/ad.js$script,redirect=noopjs",
        "127.0.0.1##+js(json-prune-fetch-response, ads)",
        "127.0.0.1##+js(trusted-set, trustedTarget, changed)",
        "$removeparam=utm_source",
        "||127.0.0.1^$image,removeparam=utm_source",
    ]
)


requested_paths = []


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        requested_paths.append(self.path)
        body, content_type = PAGE, "text/html; charset=utf-8"
        if self.path == "/ad.js":
            body, content_type = b"window.adLoaded = true;", "text/javascript"
        elif self.path == "/data.json":
            body, content_type = b'{"ads": [1, 2], "news": "ok"}', "application/json"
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
    page_url = f"http://127.0.0.1:{server.server_address[1]}/"

    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as directory:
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

            command("url", {"url": page_url + "?id=4&utm_source=mail"})
            wait_for("return document.readyState === 'complete' && !!window.results;", "the page")

            results = script("return window.results;")
            assert results["set"] is False, results
            assert results["aopr"] == "aborted", results
            assert results["noGlobals"] is True, results
            assert results["trusted"] == "original", results

            wait_for("return window.results.adScript !== undefined && window.results.json !== undefined;", "the stand-in and the data")
            results = script("return window.results;")
            assert results["adScript"] == "stand-in", results
            assert results["json"] == {"news": "ok"}, results

            wait_for("return !document.getElementById('sponsor');", "the removed element")
            wait_for("return getComputedStyle(document.getElementById('ad')).display === 'none';", "the hidden element")
            assert script("return getComputedStyle(document.getElementById('news')).display !== 'none';")
            wait_for("return getComputedStyle(document.getElementById('pathMatches')).display === 'none';", "the rule for the path")
            wait_for("return getComputedStyle(document.getElementById('pathUpward')).opacity === '0.5';", "the style for the path")
            assert script("return getComputedStyle(document.getElementById('pathDiffers')).display !== 'none';")
            # Elements that come later are found as well, whatever the page did to its timers.
            script("window.setTimeout = () => 0; const late = document.createElement('p'); late.className = 'path';"
                " late.id = 'late'; document.querySelector('.feed').append(late);")
            wait_for("return getComputedStyle(document.getElementById('late')).display === 'none';", "the late element")
            assert script("return window.results.searchesBelowElements;") == 0
            assert script("return location.search;") == "?id=4", script("return location.href;")
            assert "/pixel.gif?size=1" in requested_paths, requested_paths
            assert not any("utm_source" in path for path in requested_paths), requested_paths
            print("PASS: scriptlets, redirects and procedural cosmetic rules apply to the page")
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
