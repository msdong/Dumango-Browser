#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# The pages taking over passwords and bookmarks refuse a file that is too large before they read it, and read others.

import argparse
import json
import runpy
import subprocess
import tempfile
import time

from pathlib import Path

helpers = runpy.run_path(str(Path(__file__).with_name("test-webdriver-delete-session.py")))

LIMIT = 64 * 1024 * 1024

WATCH_READS = """
window.reads = 0;
for (const [prototype, name] of [[Blob.prototype, "text"], [Blob.prototype, "arrayBuffer"], [FileReader.prototype, "readAsText"]]) {
    const original = prototype[name];
    prototype[name] = function (...args) { ++window.reads; return original.apply(this, args); };
}
"""

# NB: The page that is tested holds the large file, but never reads it.
CHOOSE_FILE = """
const [selector, size] = arguments;
const input = document.querySelector(selector);
const transfer = new DataTransfer();
transfer.items.add(new File([new Uint8Array(size)], "import.txt"));
input.files = transfer.files;
input.dispatchEvent(new Event("change"));
"""


def run_test(webdriver_binary):
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as directory:
        profile = Path(directory)
        (profile / "config").mkdir(parents=True)
        (profile / "config" / "Settings.json").write_text(json.dumps({"firstRunComplete": True}))
        process, port = helpers["launch_webdriver"](webdriver_binary, "--headless", "--profile-path", str(profile))
        session = None
        try:
            status, payload, raw = helpers["request"](port, "POST", "/session", {"capabilities": {"alwaysMatch": {"ladybird:headless": True}}})
            assert status == 200, raw
            session = payload["value"]["sessionId"]

            def call(method, path, body=None):
                status, payload, raw = helpers["request"](port, method, f"/session/{session}/{path}", body)
                assert status == 200, raw
                return payload["value"]

            def script(source, *args):
                return call("POST", "execute/sync", {"script": source, "args": list(args)})

            def wait_for(source, what):
                for _ in range(100):
                    if script(source):
                        return
                    time.sleep(0.1)
                raise AssertionError(f"timed out waiting for {what}")

            def check(url, ready, file_input, message, submit=""):
                call("POST", "url", {"url": url})
                wait_for(f"return document.readyState === 'complete' && ({ready});", url)
                script(WATCH_READS)
                script(CHOOSE_FILE, file_input, LIMIT + 1)
                script(submit)
                wait_for(f"return document.querySelector('{message}').textContent.includes('größer als 64 MiB');", f"the refusal in {url}")
                assert script("return window.reads;") == 0, f"{url} read the file"

                script(CHOOSE_FILE, file_input, 16)
                script(submit)
                wait_for("return window.reads === 1;", f"a small file being read in {url}")
                wait_for(f"return !document.querySelector('{message}').textContent.includes('64 MiB');", f"another message in {url}")

            check(
                "about:settings#passwords",
                "document.querySelector('#passwords-import-form')",
                "#passwords-import-file",
                "#passwords-transfer-hint",
                "document.querySelector('#passwords-import-input').value = 'x'; document.querySelector('#passwords-import-form').requestSubmit();",
            )
            check(
                "about:settings",
                "document.querySelector('#import-browser-data .import-status')",
                "#import-browser-data .import-passwords input[type=file]",
                "#import-browser-data .import-status",
            )
            check("about:bookmarks", "document.querySelector('#import-file')", "#import-file", "#import-status")

            print("PASS: files that are too large are refused before they are read")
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
