#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# about:bookmarks finds bookmarks that lead to the same page, previews which of them go, merges them, and lets folders
# be dragged around its folder panel.

import argparse
import json
import os
import runpy
import subprocess
import tempfile
import time

from pathlib import Path

helpers = runpy.run_path(str(Path(__file__).with_name("test-webdriver-delete-session.py")))

# Two pages are saved more than once. The fragment of one copy does not make it another page.
BOOKMARKS_FILE = """<!DOCTYPE NETSCAPE-Bookmark-file-1>
<META HTTP-EQUIV="Content-Type" CONTENT="text/html; charset=UTF-8">
<TITLE>Bookmarks</TITLE>
<H1>Bookmarks</H1>
<DL><p>
    <DT><H3 ADD_DATE="1700000000">Ordner A</H3>
    <DL><p>
        <DT><A HREF="https://dup.example/page" ADD_DATE="1700000001">Seite</A>
    </DL><p>
    <DT><H3 ADD_DATE="1700000000">Ordner B</H3>
    <DL><p>
        <DT><A HREF="https://dup.example/page#abschnitt" ADD_DATE="1600000000"></A>
    </DL><p>
    <DT><A HREF="https://dup.example/page" ADD_DATE="1800000000">Seite Kopie</A>
    <DT><A HREF="https://zwei.example/" ADD_DATE="1500000000"></A>
    <DT><A HREF="https://zwei.example/" ADD_DATE="1900000000">Zwei</A>
    <DT><A HREF="https://einzeln.example/" ADD_DATE="1700000000">Einzeln</A>
</DL><p>
"""


def all_bookmarks(items):
    for item in items:
        if item.get("type") == "folder":
            yield from all_bookmarks(item.get("children", []))
        else:
            yield item


def find_folder(items, title):
    for item in items:
        if item.get("type") == "folder":
            if item.get("title") == title:
                return item
            found = find_folder(item.get("children", []), title)
            if found:
                return found
    return None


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

            bookmarks_file = Path(directory) / "config" / "Bookmarks.json"

            def saved_items(condition, what):
                deadline = time.monotonic() + 10
                while time.monotonic() < deadline:
                    if bookmarks_file.exists():
                        try:
                            items = json.loads(bookmarks_file.read_text())["items"]
                        except (ValueError, KeyError):
                            items = None
                        if items is not None and condition(items):
                            return items
                    time.sleep(0.1)
                raise AssertionError(f"Timed out waiting for {what}: {bookmarks_file.read_text()}")

            command("url", {"url": "about:bookmarks"})
            wait_for("return !!document.getElementById('import-file');", "the bookmarks page")
            script(
                """
                const [contents] = arguments;
                const input = document.getElementById('import-file');
                const transfer = new DataTransfer();
                transfer.items.add(new File([contents], 'bookmarks.html', { type: 'text/html' }));
                input.files = transfer.files;
                input.dispatchEvent(new Event('change'));
            """,
                BOOKMARKS_FILE,
            )
            wait_for(
                "return document.getElementById('import-status').textContent.startsWith('6 Lesezeichen');",
                "the import to be reported",
            )
            saved_items(lambda items: find_folder(items, "Ordner B") is not None, "the import to be saved")

            # The review lists both pages, and by default keeps a bookmark with a title, the oldest of those.
            script("document.getElementById('duplicates-button').click();")
            wait_for("return document.querySelectorAll('.duplicate-group').length === 2;", "the duplicates review")
            review = script("""
                return [...document.querySelectorAll('.duplicate-group')].map(group => ({
                    url: group.querySelector('h3 .url').textContent,
                    kept: group.querySelector('.duplicate-entry:not(.will-remove) .entry-title').textContent,
                    removed: [...group.querySelectorAll('.duplicate-entry.will-remove .entry-title')].map(e => e.textContent),
                }));
            """)
            by_url = {group["url"]: group for group in review}
            assert set(by_url) == {"dup.example/page", "zwei.example"}, review
            assert by_url["dup.example/page"]["kept"] == "Seite", review
            assert len(by_url["dup.example/page"]["removed"]) == 2, review
            assert by_url["zwei.example"]["kept"] == "Zwei", review
            summary = script("return document.querySelector('.duplicates-summary p').textContent;")
            assert "2 Adressen" in summary and "Die anderen 3 werden" in summary, summary

            # Choosing the untitled copy of the second page keeps it, and it takes the title of the copy that goes.
            script("""
                const group = [...document.querySelectorAll('.duplicate-group')]
                    .find(group => group.querySelector('h3 .url').textContent === 'zwei.example');
                const untitled = [...group.querySelectorAll('.duplicate-entry')]
                    .find(entry => entry.querySelector('.entry-title').textContent !== 'Zwei');
                untitled.querySelector('input').click();
            """)
            wait_for(
                """
                const group = [...document.querySelectorAll('.duplicate-group')]
                    .find(group => group.querySelector('h3 .url').textContent === 'zwei.example');
                return group.querySelector('.duplicate-entry.will-remove .entry-title').textContent === 'Zwei';
            """,
                "the preview to follow the choice",
            )

            script("document.getElementById('merge-duplicates').click();")
            wait_for(
                "return document.getElementById('import-status').textContent === '3 doppelte Lesezeichen entfernt.';",
                "the merge to be reported",
            )
            items = saved_items(
                lambda items: sum(1 for b in all_bookmarks(items) if b.get("url", "").startswith("https://dup.example/")) == 1,
                "the duplicates to be removed",
            )
            urls = [bookmark.get("url") for bookmark in all_bookmarks(items)]
            assert urls.count("https://zwei.example/") == 1, urls
            assert "https://einzeln.example/" in urls, urls
            kept_page = next(b for b in all_bookmarks(items) if b.get("url", "").startswith("https://dup.example/"))
            assert kept_page.get("title") == "Seite", kept_page
            kept_second = next(b for b in all_bookmarks(items) if b.get("url") == "https://zwei.example/")
            assert kept_second.get("title") == "Zwei", kept_second
            assert kept_second.get("dateAdded") == 1500000000 * 1000, kept_second

            # A second search finds nothing more.
            script("document.getElementById('duplicates-button').click();")
            wait_for(
                "return document.querySelector('.empty')?.textContent === 'Keine doppelten Lesezeichen gefunden.';",
                "the empty review",
            )

            # In the folder panel, a folder dropped onto another goes inside it, and one dropped below another goes
            # next to it.
            def drag_folder(title, target_title, position):
                script(
                    """
                    const [title, targetTitle, position] = arguments;
                    const link = name => [...document.querySelectorAll('.folder-link')]
                        .find(link => link.querySelector('.name').textContent === name);
                    const source = link(title);
                    const target = link(targetTitle);
                    const rect = target.getBoundingClientRect();
                    const ratio = position === 'inside' ? 0.5 : position === 'above' ? 0.1 : 0.9;
                    const clientY = rect.top + rect.height * ratio;
                    const dataTransfer = new DataTransfer();
                    source.dispatchEvent(new DragEvent('dragstart', { bubbles: true, cancelable: true, dataTransfer }));
                    target.dispatchEvent(new DragEvent('dragover', { bubbles: true, cancelable: true, dataTransfer, clientY }));
                    target.dispatchEvent(new DragEvent('drop', { bubbles: true, cancelable: true, dataTransfer, clientY }));
                    source.dispatchEvent(new DragEvent('dragend', { bubbles: true, cancelable: true, dataTransfer }));
                """,
                    title,
                    target_title,
                    position,
                )

            wait_for(
                "return [...document.querySelectorAll('.folder-link .name')].some(n => n.textContent === 'Ordner B');",
                "the folder panel",
            )
            drag_folder("Ordner B", "Ordner A", "inside")
            items = saved_items(
                lambda items: find_folder(find_folder(items, "Ordner A").get("children", []), "Ordner B") is not None,
                "the folder to be moved inside the other",
            )

            # A folder cannot go into one of its own folders: dropping the parent on its child changes nothing.
            wait_for(
                "return [...document.querySelectorAll('.folder-link .name')].some(n => n.textContent === 'Ordner B');",
                "the folder panel to show the moved folder",
            )
            drag_folder("Ordner A", "Ordner B", "inside")
            time.sleep(0.5)
            items = json.loads(bookmarks_file.read_text())["items"]
            assert find_folder(find_folder(items, "Ordner A").get("children", []), "Ordner B") is not None, items

            # Dropped below its old parent, the folder is back next to it, in the folder of the import, right after it.
            drag_folder("Ordner B", "Ordner A", "below")

            def ordner_b_follows_a(items):
                imported = find_folder(items, "Importierte Lesezeichen")
                if imported is None:
                    return False
                titles = [item.get("title") for item in imported.get("children", []) if item.get("type") == "folder"]
                return "Ordner A" in titles and "Ordner B" in titles and titles.index("Ordner B") == titles.index("Ordner A") + 1

            saved_items(ordner_b_follows_a, "the folder to be moved next to the other")

            print("PASS: duplicate bookmarks are reviewed and merged, and folders are dragged in the folder panel")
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
    args = parser.parse_args()
    run_test(args.webdriver_binary)
