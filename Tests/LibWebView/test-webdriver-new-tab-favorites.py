#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# The new tab page keeps up to 12 favorites, like Brave in two rows of six, names them without "www.", lets the user
# edit one and move one along the row by dragging it with the mouse or with the keyboard, and keeps the new order. A
# favorite let go away from the row, or on Escape, goes back to its place. A switch shows the most visited sites
# instead.

import argparse
import json
import runpy
import subprocess
import tempfile
import time

from pathlib import Path

helpers = runpy.run_path(str(Path(__file__).with_name("test-webdriver-delete-session.py")))


def run_test(webdriver_binary):
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as directory:
        config = Path(directory) / "config"
        config.mkdir()
        favorites = [{"url": f"https://www.site{i}.example/", "title": f"www.site{i}.example"} for i in range(13)]
        (config / "Settings.json").write_text(json.dumps({"firstRunComplete": True, "newTabFavorites": favorites}))
        process, port = helpers["launch_webdriver"](webdriver_binary, "--headless", "--profile-path", directory)
        session = None
        try:
            status, payload, raw = helpers["request"](port, "POST", "/session", {"capabilities": {"alwaysMatch": {"ladybird:headless": True}}})
            assert status == 200, raw
            session = payload["value"]["sessionId"]

            def call(method, path, body=None):
                status, payload, raw = helpers["request"](port, method, f"/session/{session}/{path}", body)
                assert status == 200, raw
                return payload["value"]

            def run(script):
                return call("POST", "execute/sync", {"script": script, "args": []})

            def names():
                return run("return [...document.querySelectorAll('#favorites .tile[data-url] .name')].map(n => n.textContent)")

            def wait_for(condition, what):
                for _ in range(100):
                    value = condition()
                    if value:
                        return value
                    time.sleep(0.1)
                raise AssertionError(what)

            def saved_urls():
                settings = json.loads((config / "Settings.json").read_text())
                return [favorite["url"] for favorite in settings.get("newTabFavorites", [])]

            call("POST", "window/rect", {"width": 1300, "height": 900})
            call("POST", "url", {"url": "about:newtab"})
            shown = wait_for(lambda: names() if len(names()) else None, "favorites shown")
            assert len(shown) == 12, shown
            assert shown[0] == "site0.example", shown
            assert not run("return !!document.querySelector('#favorites .tile.add')"), "twelve favorites leave no room to add"
            rows = run("return new Set([...document.querySelectorAll('#favorites .tile[data-url]')].map(t => Math.round(t.getBoundingClientRect().top))).size")
            assert rows == 1, rows
            # Six tiles are visible; the arrows scroll the row to the others and back.
            arrows = lambda: run("return [document.getElementById('favorites-back').disabled, document.getElementById('favorites-forward').disabled]")
            assert arrows() == [True, False], arrows()
            run("document.getElementById('favorites').style.scrollBehavior = 'auto'; document.getElementById('favorites-forward').click()")
            wait_for(lambda: run("return document.getElementById('favorites').scrollLeft") > 0 or None, "row scrolled forward")
            wait_for(lambda: arrows()[0] is False or None, "back arrow shown")
            run("document.getElementById('favorites-back').click()")
            wait_for(lambda: arrows() == [True, False] or None, "row back at the start")

            # Drag the first favorite a little past the middle of the third.
            first = run("const r = document.querySelectorAll('#favorites .tile[data-url]')[0].getBoundingClientRect(); return [r.left + r.width / 2, r.top + 30]")
            third = run("const r = document.querySelectorAll('#favorites .tile[data-url]')[2].getBoundingClientRect(); return [r.left + r.width / 2 + 12, r.top + 30]")
            steps = [{"type": "pointerMove", "x": int(first[0]), "y": int(first[1])}, {"type": "pointerDown", "button": 0}]
            for fraction in (0.2, 0.4, 0.6, 0.8, 1.0):
                steps.append({"type": "pointerMove", "duration": 30, "x": int(first[0] + (third[0] - first[0]) * fraction), "y": int(first[1])})
            steps.append({"type": "pointerUp", "button": 0})
            call("POST", "actions", {"actions": [{"type": "pointer", "id": "mouse", "parameters": {"pointerType": "mouse"}, "actions": steps}]})
            wait_for(lambda: saved_urls()[:3] == ["https://www.site1.example/", "https://www.site2.example/", "https://www.site0.example/"], f"new order saved: {saved_urls()[:4]}")
            assert run("return location.href") == "about:newtab", "a drag is no click"
            wait_for(lambda: names()[:3] == ["site1.example", "site2.example", "site0.example"], "new order shown")

            def tile_center(index):
                return run(f"const r = document.querySelectorAll('#favorites .tile[data-url]')[{index}].getBoundingClientRect(); return [r.left + r.width / 2, r.top + 30, r.top]")

            def drag_steps(start, points, release=True):
                steps = [{"type": "pointerMove", "x": int(start[0]), "y": int(start[1])}, {"type": "pointerDown", "button": 0}]
                steps += [{"type": "pointerMove", "duration": 30, "x": int(x), "y": int(y)} for x, y in points]
                if release:
                    steps.append({"type": "pointerUp", "button": 0})
                call("POST", "actions", {"actions": [{"type": "pointer", "id": "mouse", "parameters": {"pointerType": "mouse"}, "actions": steps}]})

            # Dragged up and down, the favorite stays in its row; it only moves sideways.
            start = tile_center(0)
            drag_steps(start, [(start[0] + 20, start[1] + 10), (start[0] + 30, start[1] + 30)], release=False)
            top = run("return document.querySelector('#favorites .tile.dragging').getBoundingClientRect().top")
            assert abs(top - start[2]) < 1, f"dragged tile left its row: {top} vs {start[2]}"
            call("DELETE", "actions")
            time.sleep(0.5)
            wait_for(lambda: not run("return !!document.querySelector('#favorites .tile.dragging')") or None, "drag ended")
            order = saved_urls()[:3]

            # Let go far away from the row, the favorite goes back to its place and nothing changes.
            start = tile_center(0)
            third = tile_center(2)
            drag_steps(start, [(start[0] + (third[0] - start[0]) * f, start[1]) for f in (0.3, 0.6, 1.0)] + [(third[0], third[1] + 300)])
            time.sleep(0.5)
            assert saved_urls()[:3] == order, f"a drop outside the row changed the order: {saved_urls()[:3]}"
            assert names()[:3] == ["site1.example", "site2.example", "site0.example"], names()[:3]
            assert run("return location.href") == "about:newtab", "a drag is no click"

            # Escape during a drag puts the favorite back as well.
            start = tile_center(0)
            drag_steps(start, [(start[0] + (third[0] - start[0]) * f, start[1]) for f in (0.3, 0.6, 1.0)], release=False)
            call("POST", "actions", {"actions": [{"type": "key", "id": "keyboard", "actions": [{"type": "keyDown", "value": "\uE00C"}, {"type": "keyUp", "value": "\uE00C"}]}]})
            call("DELETE", "actions")
            time.sleep(0.5)
            assert saved_urls()[:3] == order and names()[:3] == ["site1.example", "site2.example", "site0.example"], names()[:3]

            # With the keyboard: Space picks the focused favorite up, the right arrow moves it, Space puts it down.
            def keys(*values):
                actions = []
                for value in values:
                    actions += [{"type": "keyDown", "value": value}, {"type": "keyUp", "value": value}]
                call("POST", "actions", {"actions": [{"type": "key", "id": "keyboard", "actions": actions}]})

            run("document.querySelectorAll('#favorites .tile[data-url]')[0].focus()")
            keys(" ")
            assert run("return document.querySelector('#favorites .tile.lifted .name')?.textContent") == "site1.example"
            assert "aufgenommen" in run("return document.getElementById('favorites-status').textContent")
            keys("\uE014", "\uE014", " ")
            wait_for(lambda: saved_urls()[:3] == ["https://www.site2.example/", "https://www.site0.example/", "https://www.site1.example/"], f"keyboard order saved: {saved_urls()[:4]}")
            wait_for(lambda: names()[:3] == ["site2.example", "site0.example", "site1.example"], "keyboard order shown")
            wait_for(lambda: run("return document.activeElement?.dataset?.url") == "https://www.site1.example/" or None, "moved favorite keeps the focus")
            # Escape puts a picked up favorite back.
            keys(" ", "\uE012", "\uE00C")
            time.sleep(0.3)
            assert names()[:3] == ["site2.example", "site0.example", "site1.example"], names()[:3]
            assert not run("return !!document.querySelector('#favorites .tile.lifted')")
            assert run("return location.href") == "about:newtab", "Space is no click"

            # Edit a favorite's name.
            run("document.querySelectorAll('#favorites .tile[data-url] .edit')[0].click()")
            run("document.getElementById('add-title').value = 'Eins'; document.getElementById('add-form').requestSubmit()")
            wait_for(lambda: names()[0] == "Eins", "edited name shown")
            assert saved_urls()[0] == "https://www.site2.example/"

            # Like Brave, the tiles can show the most visited sites instead, and the choice is kept.
            run("document.querySelector('#sites-switch [data-mode=frequent]').click()")
            wait_for(lambda: not names() and run("return !!document.querySelector('#favorites .frequent-empty, #favorites .tile')"), "most visited shown")
            wait_for(lambda: json.loads((config / "Settings.json").read_text()).get("newTabPreferences", {}).get("tiles") == "frequent", "choice kept")
            run("document.querySelector('#sites-switch [data-mode=favorites]').click()")
            wait_for(lambda: names()[:1] == ["Eins"], "favorites shown again")

            print("PASS: favorites are limited to twelve, named without www., edited and reordered by dragging and keyboard")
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
