#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Ladybird developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# about:bookmarks imports bookmarks from the HTML file other browsers export, and exports them in the same format.

import argparse
import json
import os
import runpy
import subprocess
import tempfile
import time

from pathlib import Path

helpers = runpy.run_path(str(Path(__file__).with_name("test-webdriver-delete-session.py")))

# As Chrome and Firefox export them, with a Firefox smart folder that only Firefox can open.
BOOKMARKS_FILE = """<!DOCTYPE NETSCAPE-Bookmark-file-1>
<META HTTP-EQUIV="Content-Type" CONTENT="text/html; charset=UTF-8">
<TITLE>Bookmarks</TITLE>
<H1>Bookmarks</H1>
<DL><p>
    <DT><H3 ADD_DATE="1700000000" PERSONAL_TOOLBAR_FOLDER="true">Lesezeichenleiste</H3>
    <DL><p>
        <DT><A HREF="https://example.com/" ADD_DATE="1700000001">Beispiel</A>
        <DT><H3>Nachrichten</H3>
        <DL><p>
            <DT><A HREF="https://news.example.org/?a=1&amp;b=2">A &amp; B &lt;c&gt; „Zitat“</A>
        </DL><p>
    </DL><p>
    <DT><A HREF="place:sort=8&maxResults=10">Meistbesucht</A>
    <DT><A HREF="https://ladybird.org/">Ladybird</A>
</DL><p>
"""


def run_test(webdriver_binary):
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as directory:
        environment = os.environ.copy()
        environment.setdefault("QT_QPA_PLATFORM", "offscreen")
        process, port = helpers["launch_webdriver"](webdriver_binary, "--profile-path", directory, env=environment)
        session = None
        try:
            status, payload, raw = helpers["request"](
                port, "POST", "/session", {"capabilities": {"alwaysMatch": {"ladybird:headless": False}}}
            )
            assert status == 200, raw
            session = payload["value"]["sessionId"]

            def command(path, body):
                status, payload, raw = helpers["request"](port, "POST", f"/session/{session}/{path}", body)
                assert status == 200, raw
                return payload["value"]

            def script(source, *args):
                return command("execute/sync", {"script": source, "args": list(args)})

            def wait_for(source, what, *args):
                deadline = time.monotonic() + 20
                while time.monotonic() < deadline:
                    if script(source, *args):
                        return
                    time.sleep(0.1)
                raise AssertionError(f"Timed out waiting for {what}")

            def import_file(contents, name):
                script(
                    """
                    const [contents, name] = arguments;
                    const input = document.getElementById('import-file');
                    const transfer = new DataTransfer();
                    transfer.items.add(new File([contents], name, { type: 'text/html' }));
                    input.files = transfer.files;
                    input.dispatchEvent(new Event('change'));
                """,
                    contents,
                    name,
                )

            command("url", {"url": "about:bookmarks"})
            wait_for("return !!document.getElementById('import-file');", "the bookmarks page")

            # The smart folder is left out, so three bookmarks come in.
            import_file(BOOKMARKS_FILE, "bookmarks.html")
            wait_for(
                "return document.getElementById('import-status').textContent.startsWith('3 Lesezeichen');",
                "the import to be reported",
            )

            bookmarks_file = Path(directory) / "config" / "Bookmarks.json"
            deadline = time.monotonic() + 10
            while time.monotonic() < deadline:
                if bookmarks_file.exists() and "Importierte Lesezeichen" in bookmarks_file.read_text():
                    break
                time.sleep(0.1)
            saved = bookmarks_file.read_text()
            assert "Importierte Lesezeichen" in saved, saved
            assert "https://news.example.org/?a=1&b=2" in saved, saved
            assert "place:" not in saved, saved
            assert "A & B <c> „Zitat“" in json.dumps(json.loads(saved), ensure_ascii=False), saved

            # A file without bookmarks says so, and adds nothing.
            import_file("<html><body>Keine Lesezeichen</body></html>", "leer.html")
            wait_for(
                "return document.getElementById('import-status').textContent.includes('keine Lesezeichen');",
                "the empty import to be reported",
            )

            # The script of an imported bookmark does not run in this page, which may read and change all bookmarks.
            import_file('<DL><DT><A HREF="javascript:void(window.scriptRan = true)">Skript</A></DL>', "skript.html")
            wait_for(
                "return document.getElementById('import-status').textContent.startsWith('1 Lesezeichen');",
                "the import of the script to be reported",
            )
            script("""
                const search = document.getElementById('search-input');
                search.value = 'Skript';
                search.dispatchEvent(new Event('input'));
            """)
            wait_for(
                "return [...document.querySelectorAll('a.title')].some(a => a.textContent === 'Skript');",
                "the bookmark with the script",
            )
            script("[...document.querySelectorAll('a.title')].find(a => a.textContent === 'Skript').click();")
            time.sleep(0.5)
            assert script("return window.scriptRan === undefined;"), "the script of a bookmark ran in about:bookmarks"
            script("""
                const search = document.getElementById('search-input');
                search.value = '';
                search.dispatchEvent(new Event('input'));
            """)

            # The export goes to a file dialog, so this catches what would be written to the file.
            script("""
                window.exportedBookmarks = null;
                const send = ladybird.sendMessage.bind(ladybird);
                ladybird.sendMessage = (name, data) => {
                    if (name === 'exportBookmarks') {
                        window.exportedBookmarks = data;
                        return;
                    }
                    return send(name, data);
                };
            """)
            # NB: The default bookmarks show before the imported ones, so the wait is for one of those.
            wait_for(
                "return document.querySelectorAll('[role=listitem], .row').length > 2;",
                "the imported bookmarks to be shown",
            )
            script("document.getElementById('export-button').click();")
            wait_for("return typeof window.exportedBookmarks === 'string';", "the export")
            exported = script("return window.exportedBookmarks;")
            assert exported.startswith("<!DOCTYPE NETSCAPE-Bookmark-file-1>"), exported
            assert "&#38;" in exported and "&#60;" in exported, exported

            # What was exported reads back as the same bookmarks, special characters and all.
            assert script(
                """
                const doc = new DOMParser().parseFromString(arguments[0], 'text/html');
                const anchors = [...doc.querySelectorAll('A')];
                return anchors.some(a => a.textContent === 'A & B <c> „Zitat“' && a.getAttribute('href') === 'https://news.example.org/?a=1&b=2')
                    && anchors.some(a => a.getAttribute('href') === 'https://ladybird.org/')
                    && [...doc.querySelectorAll('H3')].some(h => h.textContent === 'Nachrichten');
            """,
                exported,
            ), exported
            print("PASS: bookmarks are imported from and exported to the HTML format of other browsers")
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
