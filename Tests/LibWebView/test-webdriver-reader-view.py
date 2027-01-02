#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Ladybird developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# The reader view is offered for a page with an article, shows the article at about:reader, and goes back to the page.
# A page without an article is not offered it.

import argparse
import json
import runpy
import subprocess
import tempfile
import time

from pathlib import Path

helpers = runpy.run_path(str(Path(__file__).with_name("test-webdriver-delete-session.py")))

ARTICLE_URL = "https://news.example/artikel"
LINKS_URL = "https://news.example/uebersicht"

PARAGRAPH = (
    "Die neue Brücke ist 420 Meter lang und hat zwei Fahrspuren, einen breiten Radweg und einen Fußweg, und sie "
    "ersetzt einen Bau aus den sechziger Jahren, der über die Jahre marode geworden war, wie die Stadt mitteilte."
)

ARTICLE_PAGE = f"""<!doctype html>
<html lang="de"><head><meta charset="utf-8"><title>Brücke eröffnet | Beispiel-Zeitung</title><meta name="author" content="Erika Muster"></head>
<body>
<nav><a href="/">Start</a> <a href="/politik">Politik</a> NAVIGATION-TEXT</nav>
<article>
<h1>Neue Brücke eröffnet</h1>
<p>{PARAGRAPH}</p>
<p>{PARAGRAPH}</p>
<p onclick="alert(1)">{PARAGRAPH}</p>
<script>window.unused = "SKRIPT-TEXT";</script>
<p>{PARAGRAPH}</p>
</article>
<aside class="sidebar"><p>SEITENLEISTE-TEXT mit vielen Wörtern, die nicht zum Artikel gehören, aber lang genug sind.</p></aside>
</body></html>"""

LINKS_PAGE = """<!doctype html><meta charset="utf-8"><title>Übersicht</title>
<ul><li><a href="/1">Ein Artikel</a></li><li><a href="/2">Noch ein Artikel</a></li></ul><p>Kurz.</p>"""


def run_test(webdriver_binary):
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as directory:
        pages = Path(directory) / "pages"
        pages.mkdir()
        (pages / "article.html").write_text(ARTICLE_PAGE)
        (pages / "links.html").write_text(LINKS_PAGE)
        resource_map = Path(directory) / "resource-map.json"
        resource_map.write_text(
            json.dumps(
                {
                    "substitutions": [
                        {"url": ARTICLE_URL, "file": str(pages / "article.html"), "content_type": "text/html"},
                        {"url": LINKS_URL, "file": str(pages / "links.html"), "content_type": "text/html"},
                    ]
                }
            )
        )

        process, port = helpers["launch_webdriver"](
            webdriver_binary, "--headless", "--profile-path", directory, "--resource-map", str(resource_map)
        )
        session = None
        try:
            status, payload, raw = helpers["request"](
                port,
                "POST",
                "/session",
                {"capabilities": {"alwaysMatch": {"ladybird:headless": True, "ladybird:enableTestHooks": True}}},
            )
            assert status == 200, raw
            session = payload["value"]["sessionId"]

            def call(method, path, body=None):
                status, payload, raw = helpers["request"](port, method, f"/session/{session}/{path}", body)
                assert status == 200, raw
                return payload["value"]

            def script(source, *args):
                return call("POST", "execute/sync", {"script": source, "args": list(args)})

            def reader_state():
                return call("GET", "ladybird/reader-view-state")

            def wait_until(check, what):
                deadline = time.monotonic() + 30
                while time.monotonic() < deadline:
                    if check():
                        return
                    time.sleep(0.1)
                raise AssertionError(f"Timed out waiting for {what}")

            # The page has an article, so the reader view is offered once it has loaded.
            call("POST", "url", {"url": ARTICLE_URL})
            wait_until(lambda: reader_state()["available"], "the reader view to be offered")
            assert not reader_state()["active"]

            # It shows the article, without the rest of the page.
            call("POST", "ladybird/toggle-reader-view", {})
            wait_until(lambda: call("GET", "url") == "about:reader", "the reader view to open")
            wait_until(lambda: script("return !document.getElementById('article').hidden;"), "the article")
            title = script("return document.getElementById('title').textContent;")
            assert title == "Neue Brücke eröffnet", title
            assert "Erika Muster" in script("return document.getElementById('byline').textContent;")
            content = script("return document.getElementById('content').innerHTML;")
            text = script("return document.getElementById('content').textContent;")
            assert text.count("420 Meter lang") == 4, text
            for marker in ("NAVIGATION-TEXT", "SKRIPT-TEXT", "SEITENLEISTE-TEXT"):
                assert marker not in text, marker
            assert "onclick" not in content and "<script" not in content, content
            assert script("return document.getElementById('source').getAttribute('href');") == ARTICLE_URL
            assert reader_state()["active"]

            # Leaving it goes back to the page.
            call("POST", "ladybird/toggle-reader-view", {})
            wait_until(lambda: call("GET", "url") == ARTICLE_URL, "the page to come back")
            wait_until(lambda: not reader_state()["active"], "the reader view to close")

            # A page without an article is not offered the reader view, and asking for it changes nothing.
            call("POST", "url", {"url": LINKS_URL})
            time.sleep(1)
            assert not reader_state()["available"]
            call("POST", "ladybird/toggle-reader-view", {})
            time.sleep(0.5)
            assert call("GET", "url") == LINKS_URL

            # The article can be saved to the reading list from the reader view.
            call("POST", "url", {"url": ARTICLE_URL})
            wait_until(lambda: reader_state()["available"], "the reader view to be offered again")
            call("POST", "ladybird/toggle-reader-view", {})
            wait_until(lambda: call("GET", "url") == "about:reader", "the reader view to open again")
            wait_until(lambda: script("return !document.getElementById('article').hidden;"), "the article again")
            assert not script("return document.getElementById('save').hidden;")
            script("document.getElementById('save').click();")
            wait_until(
                lambda: script("return document.getElementById('save').getAttribute('aria-pressed') === 'true';"),
                "the article to be saved",
            )

            # The reading list shows it as unread, and opens the saved text without the page.
            call("POST", "url", {"url": "about:readinglist"})
            wait_until(lambda: script("return document.querySelectorAll('#list .entry').length === 1;"), "the reading list")
            assert script("return document.querySelector('#list .entry a').textContent;") == "Neue Brücke eröffnet"
            assert not script("return document.querySelector('#list .entry').classList.contains('read');")
            saved_url = script("return document.querySelector('#list .entry a').href;")
            assert saved_url.startswith("about:reader#saved="), saved_url
            call("POST", "url", {"url": saved_url})
            wait_until(lambda: script("return !document.getElementById('article')?.hidden;"), "the saved article")
            assert "420 Meter lang" in script("return document.getElementById('content').textContent;")
            assert not script("return document.getElementById('saved-hint').hidden;")

            # Reading it marked it read; it can be marked unread again and removed.
            call("POST", "url", {"url": "about:readinglist"})
            wait_until(lambda: script("return document.querySelector('#list .entry')?.classList.contains('read') === true;"), "the article to be read")
            script("document.querySelector('#list .entry .toggle-read').click();")
            wait_until(lambda: script("return document.querySelector('#list .entry')?.classList.contains('read') === false;"), "the article to be unread")
            script("document.querySelector('#list .entry .remove').click();")
            wait_until(lambda: script("return document.querySelectorAll('#list .entry').length === 0 && !document.getElementById('empty').hidden;"), "the list to be empty")

            # The list is kept with the profile.
            assert (Path(directory) / "data" / "ReadingList.json").exists()

            print("PASS: the reader view shows a page's article, goes back to the page, and saves articles to the reading list")
        finally:
            if session is not None:
                helpers["request"](port, "DELETE", f"/session/{session}")
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("webdriver_binary")
    run_test(parser.parse_args().webdriver_binary)
