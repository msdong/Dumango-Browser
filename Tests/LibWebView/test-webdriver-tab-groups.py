#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# Tab groups: tabs join and leave groups, a group's tabs stay side by side, its chip collapses it, and the groups come
# back when the browser restores its session.

import argparse
import base64
import http.server
import json
import os
import runpy
import subprocess
import tempfile
import threading
import time

from pathlib import Path

helpers = runpy.run_path(str(Path(__file__).with_name("test-webdriver-delete-session.py")))


class Browser:
    def __init__(self, webdriver_binary, profile_directory):
        environment = os.environ.copy()
        environment.setdefault("QT_QPA_PLATFORM", "offscreen")
        self.process, self.port = helpers["launch_webdriver"](
            webdriver_binary, "--profile-path", profile_directory, env=environment
        )
        status, payload, raw = helpers["request"](
            self.port,
            "POST",
            "/session",
            {"capabilities": {"alwaysMatch": {"ladybird:headless": False, "ladybird:enableTestHooks": True}}},
        )
        assert status == 200, raw
        self.session = payload["value"]["sessionId"]

    def ui(self, command, **arguments):
        status, payload, raw = helpers["request"](
            self.port, "POST", f"/session/{self.session}/ladybird/browser-ui-command", {"command": command, **arguments}
        )
        assert status == 200, raw
        return payload["value"]

    def ui_error(self, command, **arguments):
        status, payload, raw = helpers["request"](
            self.port, "POST", f"/session/{self.session}/ladybird/browser-ui-command", {"command": command, **arguments}
        )
        assert status != 200, raw
        return payload["value"]["message"]

    def close(self):
        try:
            helpers["request"](self.port, "DELETE", f"/session/{self.session}")
        finally:
            self.process.terminate()
            try:
                self.process.wait(timeout=10)
            except subprocess.TimeoutExpired:
                self.process.kill()
                self.process.wait()


def groups_of(state):
    return [tab.get("group", {}).get("id") for tab in state["tabs"]]


def assert_groups_side_by_side(state):
    seen = []
    previous = None
    for group in groups_of(state):
        if group is not None and group != previous:
            assert group not in seen, f"a group's tabs are apart: {groups_of(state)}"
            seen.append(group)
        previous = group


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        body = f"<!doctype html><title>Seite {self.path}</title><p>{self.path}".encode()
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, format, *args):
        pass


def run_test(webdriver_binary):
    # Only tabs with a page come back with a session, so every tab gets one.
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    base_url = f"http://127.0.0.1:{server.server_port}"
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as directory:
        browser = Browser(webdriver_binary, directory)
        try:
            helpers["request"](browser.port, "POST", f"/session/{browser.session}/url", {"url": f"{base_url}/0"})
            for number in range(1, 5):
                state = browser.ui("open-tab", url=f"{base_url}/{number}")
            assert len(state["tabs"]) == 5, state

            # A new group, named and colored as asked, holds the tab.
            state = browser.ui("group-tab", index=1, title="Arbeit", color=1)
            group = state["tabs"][1]["group"]
            assert group["title"] == "Arbeit" and group["color"] == 1 and not group["collapsed"], state
            group_id = group["id"]

            # A tab added to the group from further along comes to stand beside its tabs.
            state = browser.ui("group-tab", index=3, group=group_id)
            assert groups_of(state)[:3] == [None, group_id, group_id], state
            assert_groups_side_by_side(state)

            # The group's chip shows in its color, once the tabs that just opened have grown into place.
            time.sleep(1)
            picture = browser.ui("group-label-image", group=group_id)
            assert picture["width"] > 0 and picture["height"] > 0, picture
            image = base64.b64decode(picture["image"])
            assert image.startswith(b"\x89PNG"), "the tab strip's picture is no PNG"
            if os.environ.get("TAB_GROUPS_PICTURE"):
                Path(os.environ["TAB_GROUPS_PICTURE"]).write_bytes(image)

            # A click on the chip collapses the group, and another one opens it again.
            state = browser.ui("activate-tab", index=0)
            state = browser.ui("click-group-label", group=group_id)
            assert state["tabs"][1]["group"]["collapsed"], state
            state = browser.ui("click-group-label", group=group_id)
            assert not state["tabs"][1]["group"]["collapsed"], state

            # A collapsed group opens again once one of its tabs becomes the current one.
            state = browser.ui("collapse-group", group=group_id, collapsed=True)
            assert state["tabs"][1]["group"]["collapsed"], state
            state = browser.ui("activate-tab", index=2)
            assert not state["tabs"][2]["group"]["collapsed"], state

            # Collapsing the group with the current tab in it moves the selection out of the group.
            state = browser.ui("collapse-group", group=group_id, collapsed=True)
            assert state["current"] not in (1, 2), state
            state = browser.ui("collapse-group", group=group_id, collapsed=False)

            # A tab moved in among the group's tabs joins the group, and a tab moved away from them leaves it.
            state = browser.ui("move-tab", **{"from": 4, "to": 2})
            assert groups_of(state)[:4] == [None, group_id, group_id, group_id], state
            state = browser.ui("move-tab", **{"from": 2, "to": 5})
            assert groups_of(state) == [None, group_id, group_id, None, None], state
            assert_groups_side_by_side(state)

            # A pinned tab belongs to no group.
            state = browser.ui("pin-tab", index=1)
            assert state["tabs"][0]["pinned"] and "group" not in state["tabs"][0], state
            assert groups_of(state).count(group_id) == 1, state
            assert_groups_side_by_side(state)

            # A new tab in the group opens after its tabs.
            state = browser.ui("new-tab-in-group", group=group_id)
            assert groups_of(state).count(group_id) == 2, state
            assert_groups_side_by_side(state)

            # A tab leaves its group, and the group's other tab stays in it.
            member = groups_of(state).index(group_id)
            state = browser.ui("ungroup-tab", index=member)
            assert groups_of(state).count(group_id) == 1, state
            assert_groups_side_by_side(state)

            # Ungrouping lets every tab go, and the group is gone.
            state = browser.ui("ungroup", group=group_id)
            assert all(group is None for group in groups_of(state)), state
            assert "No such group" in browser.ui_error("collapse-group", group=group_id)

            # A restored session gives the tabs back their groups, with their names, colors and being collapsed. The
            # current tab never hides in a collapsed group, which opens for it.
            state = browser.ui("activate-tab", index=1)
            travel = {"key": 41, "title": "Reise", "color": 4, "collapsed": True}
            work = {"key": 42, "title": "", "color": 7, "collapsed": True}
            kept_groups = [None] * len(state["tabs"])
            kept_groups[1] = work
            kept_groups[3] = travel
            kept_groups[4] = travel
            state = browser.ui("restore-tab-groups", tabs=kept_groups)
            restored = [tab.get("group") for tab in state["tabs"]]
            expected_ids = [None] * len(state["tabs"])
            expected_ids[1], expected_ids[3], expected_ids[4] = 42, 41, 41
            assert [group and group["id"] for group in restored] == expected_ids, state
            assert restored[3]["title"] == "Reise" and restored[3]["color"] == 4 and restored[3]["collapsed"], state
            assert restored[1]["title"] == "" and not restored[1]["collapsed"], state
            assert_groups_side_by_side(state)

            # A group created after the restore gets an id of its own.
            state = browser.ui("group-tab", index=2, title="Neu", color=2)
            assert state["tabs"][2]["group"]["id"] not in (41, 42), state
        finally:
            browser.close()

    server.shutdown()
    server.server_close()
    print("PASS: tab groups keep their tabs together, collapse from their chip and come back with the session")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("webdriver_binary")
    run_test(parser.parse_args().webdriver_binary)
