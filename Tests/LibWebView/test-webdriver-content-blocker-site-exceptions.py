#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Ladybird developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# A site can be added to the sites where content blocking is off from the settings page, by its name or by a whole
# address, and is saved with the other settings.

import argparse
import json
import runpy
import subprocess
import tempfile
import time

from pathlib import Path

helpers = runpy.run_path(str(Path(__file__).with_name("test-webdriver-delete-session.py")))


def run_test(webdriver_binary):
    # The browser may still write its caches for a moment after WebDriver has exited.
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as directory:
        config = Path(directory) / "config"
        config.mkdir()
        settings_file = config / "Settings.json"
        settings_file.write_text(json.dumps({"contentBlockers": {"enabled": True}}))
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

            command("url", {"url": "about:settings#blocking"})
            wait_for("return !!document.querySelector('#add-content-blocker-disabled-site');", "the settings page")

            # The list is empty, so only the field to add a site shows.
            assert script("return document.querySelector('#content-blocker-disabled-sites').hidden;")

            # Something that is not a site is refused with a message, and nothing is added.
            script("""
                const input = document.querySelector('#content-blocker-disabled-site-input');
                input.value = 'not a site';
                document.querySelector('#add-content-blocker-disabled-site').click();
            """)
            assert script("return document.querySelector('#content-blocker-disabled-site-status').textContent.includes('keine gültige');")
            assert script("return document.querySelector('#content-blocker-disabled-sites').hidden;")

            # A whole address, as copied from the address bar, adds its host.
            script("""
                const input = document.querySelector('#content-blocker-disabled-site-input');
                input.value = 'https://News.Example.com/some/article?x=1';
                input.dispatchEvent(new KeyboardEvent('keydown', { key: 'Enter', bubbles: true }));
            """)
            wait_for(
                "return [...document.querySelectorAll('#content-blocker-disabled-sites .item-name')].some(e => e.textContent === 'news.example.com');",
                "the added site to be listed",
            )
            assert script("return !document.querySelector('#content-blocker-disabled-sites').hidden;")
            assert script("return document.querySelector('#content-blocker-disabled-site-input').value === '';")

            # A bare host name works too.
            script("""
                document.querySelector('#content-blocker-disabled-site-input').value = 'example.org';
                document.querySelector('#add-content-blocker-disabled-site').click();
            """)
            wait_for(
                "return [...document.querySelectorAll('#content-blocker-disabled-sites .item-name')].some(e => e.textContent === 'example.org');",
                "the second site to be listed",
            )

            def saved_sites():
                saved = json.loads(settings_file.read_text())
                return set(saved.get("contentBlockers", {}).get("disabledSites", []))

            deadline = time.monotonic() + 10
            while saved_sites() != {"news.example.com", "example.org"} and time.monotonic() < deadline:
                time.sleep(0.1)
            assert saved_sites() == {"news.example.com", "example.org"}, settings_file.read_text()

            # Turning blocking back on for a site removes it from the list.
            script("""
                const row = [...document.querySelectorAll('#content-blocker-disabled-sites > div')]
                    .find(r => r.querySelector('.item-name').textContent === 'example.org');
                row.querySelector('button').click();
            """)
            wait_for(
                "return ![...document.querySelectorAll('#content-blocker-disabled-sites .item-name')].some(e => e.textContent === 'example.org');",
                "the site to be removed",
            )
            print("PASS: sites can be added to and removed from the content blocking exceptions in settings")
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
