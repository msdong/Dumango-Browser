#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# The life of a filter list as the user sees it: a subscription is loaded and applies, an update replaces its rules,
# the list and the whole blocker are switched off and on again, and an own rule as "Element blockieren" adds it hides
# its element. After a restart, with the list's server gone, everything applies at once from what the browser stored,
# and the stored index of the lists is used again rather than built anew.

import http.server
import json
import runpy
import subprocess
import sys
import tempfile
import threading
import time

from pathlib import Path

helpers = runpy.run_path(str(Path(__file__).with_name("test-webdriver-delete-session.py")))
request = helpers["request"]

state = {"list": "", "list_online": True}

PAGE = b"""<!DOCTYPE html>
<html><head>
<script>window.ran = [];</script>
<script src="/ad-one.js"></script>
<script src="/ad-two.js"></script>
</head><body>
<div class="ad-one">Anzeige eins</div>
<div class="ad-two">Anzeige zwei</div>
<div class="picked">Vom Nutzer blockiert</div>
<div class="news">Nachrichten</div>
</body></html>
"""

LIST_ONE = "! Title: Test\n||127.0.0.1^*/ad-one.js\n127.0.0.1##.ad-one\n"
LIST_TWO = "! Title: Test\n||127.0.0.1^*/ad-two.js\n127.0.0.1##.ad-two\n"


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path == "/list.txt":
            if not state["list_online"]:
                self.send_response(503)
                self.end_headers()
                return
            body, content_type = state["list"].encode(), "text/plain; charset=utf-8"
        elif self.path in ("/ad-one.js", "/ad-two.js"):
            name = self.path[1:-3]
            body, content_type = f"window.ran.push('{name}');".encode(), "text/javascript"
        else:
            body, content_type = PAGE, "text/html; charset=utf-8"
        self.send_response(200)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


class Browser:
    def __init__(self, webdriver_binary, profile):
        self.process, self.port = helpers["launch_webdriver"](webdriver_binary, "--headless", "--profile-path", str(profile))
        self.session = helpers["create_session"](self.port)
        self.command("timeouts", {"script": 60000})
        status, payload, raw = request(self.port, "GET", f"/session/{self.session}/window")
        assert status == 200, raw
        self.settings_window = payload["value"]
        self.page_window = self.command("window/new", {"type": "tab"})["handle"]

    def command(self, path, body):
        status, payload, raw = request(self.port, "POST", f"/session/{self.session}/{path}", body)
        assert status == 200, raw
        return payload["value"]

    def script(self, source, *args):
        return self.command("execute/sync", {"script": source, "args": list(args)})

    def settings(self, name="loadCurrentSettings", data=None):
        self.command("window", {"handle": self.settings_window})
        if self.script("return location.href") != "about:settings#blocking":
            self.command("url", {"url": "about:settings#blocking"})
            # NB: The page asks for the settings itself as it opens; that answer must not be taken for ours.
            self.settings()
        return self.command(
            "execute/async",
            {
                "script": """
                const [name, data, done] = arguments;
                const receive = event => {
                    if (event.detail.name !== 'loadSettings') return;
                    if (!Object.hasOwn(event.detail.data, 'firstRunComplete')) return;
                    if (event.detail.data.contentBlockerListUpdateInProgress) {
                        setTimeout(() => ladybird.sendMessage('loadCurrentSettings'), 50);
                        return;
                    }
                    document.removeEventListener('WebUIMessage', receive);
                    done(event.detail.data);
                };
                document.addEventListener('WebUIMessage', receive);
                if (name !== 'loadCurrentSettings') ladybird.sendMessage(name, data);
                ladybird.sendMessage('loadCurrentSettings');
            """,
                "args": [name, data],
            },
        )

    # What ran and what shows on the page, once the rules of the moment have reached a fresh load of it.
    def page(self, url, expected=None):
        self.command("window", {"handle": self.page_window})
        deadline = time.monotonic() + 20
        while True:
            self.command("url", {"url": url})
            seen = self.script(
                """
                const shown = name => getComputedStyle(document.querySelector('.' + name)).display !== 'none';
                return { ran: window.ran.slice().sort(), shown: ['ad-one', 'ad-two', 'news', 'picked'].filter(shown) };
            """
            )
            if expected is None or seen == expected or time.monotonic() > deadline:
                return seen
            time.sleep(0.2)

    def quit(self):
        request(self.port, "DELETE", f"/session/{self.session}")
        self.process.terminate()
        try:
            self.process.wait(timeout=10)
        except subprocess.TimeoutExpired:
            self.process.kill()
            self.process.wait()


def expect(browser, url, ran, shown, what):
    expected = {"ran": ran, "shown": shown}
    seen = browser.page(url, expected)
    assert seen == expected, f"{what}: expected {expected}, saw {seen}"


def run_test(webdriver_binary):
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    base = f"http://127.0.0.1:{server.server_address[1]}"
    page_url = f"{base}/page"
    list_url = f"{base}/list.txt"
    everything = ["ad-one", "ad-two", "news", "picked"]

    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as directory:
        profile = Path(directory)
        (profile / "config").mkdir()
        (profile / "config" / "Settings.json").write_text(
            json.dumps({"contentBlockers": {"enabled": True, "builtInLists": {"easyList": False}}})
        )

        browser = Browser(webdriver_binary, profile)
        try:
            expect(browser, page_url, ["ad-one", "ad-two"], everything, "without lists")

            # A new subscription is loaded and applies to the next load of a page.
            state["list"] = LIST_ONE
            browser.settings("addCustomContentBlockerSubscription", list_url)
            lists = browser.settings()["contentBlockerLists"]
            subscription = next(item for item in lists if item.get("url") == list_url)
            identifier = subscription["identifier"]
            expect(browser, page_url, ["ad-two"], ["ad-two", "news", "picked"], "after subscribing")

            # An update replaces the rules of the list.
            state["list"] = LIST_TWO
            browser.settings("updateContentBlockerLists", None)
            expect(browser, page_url, ["ad-one"], ["ad-one", "news", "picked"], "after the update")

            # The list off and on again.
            browser.settings("setContentBlockerListEnabled", {"identifier": identifier, "enabled": False})
            expect(browser, page_url, ["ad-one", "ad-two"], everything, "with the list off")
            browser.settings("setContentBlockerListEnabled", {"identifier": identifier, "enabled": True})
            expect(browser, page_url, ["ad-one"], ["ad-one", "news", "picked"], "with the list on again")

            # The whole blocker off and on again.
            browser.settings("setContentBlockerEnabled", False)
            expect(browser, page_url, ["ad-one", "ad-two"], everything, "with the blocker off")
            browser.settings("setContentBlockerEnabled", True)
            expect(browser, page_url, ["ad-one"], ["ad-one", "news", "picked"], "with the blocker on again")

            # A rule of the kind "Element blockieren" saves among the own filters.
            browser.settings("setCustomContentBlockerFilters", "127.0.0.1##div.picked")
            expect(browser, page_url, ["ad-one"], ["ad-one", "news"], "with an own rule")
        finally:
            browser.quit()

        indexes = list(profile.rglob("Index.bin"))
        assert len(indexes) == 1, indexes
        index = indexes[0]
        built_at = index.stat().st_mtime_ns

        # After a restart, with the list's server gone, the stored list, index and own rule apply at once.
        state["list_online"] = False
        browser = Browser(webdriver_binary, profile)
        try:
            browser.command("window", {"handle": browser.page_window})
            browser.command("url", {"url": page_url})
            seen = browser.page(page_url)
            assert seen == {"ran": ["ad-one"], "shown": ["ad-one", "news"]}, f"after the restart: {seen}"
            assert index.stat().st_mtime_ns == built_at, "the stored index was built again"
            lists = browser.settings()["contentBlockerLists"]
            assert any(item.get("url") == list_url and item["enabled"] for item in lists), lists
        finally:
            browser.quit()

    server.shutdown()
    print("PASS: lists load, update, switch off and on, own rules apply, and everything stays after a restart")


if __name__ == "__main__":
    run_test(sys.argv[1])
