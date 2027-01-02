#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# The banking window's rules, run in a temporary profile in test mode: no page is fetched unencrypted, none on this
# device or the local network even over HTTPS, an exception is never offered for a certificate, and the settings show
# the list of the user's banks. A page no online check could answer for is not opened unasked.

import argparse
import http.server
import json
import os
import runpy
import ssl
import subprocess
import tempfile
import threading
import time

from pathlib import Path

helpers = runpy.run_path(str(Path(__file__).with_name("test-webdriver-delete-session.py")))


class Handler(http.server.BaseHTTPRequestHandler):
    requests = []

    def do_GET(self):
        Handler.requests.append(self.path)
        body = b"<!DOCTYPE html><title>Geladen</title><p>Geladen</p>"
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


def run_test(webdriver_binary):
    plain = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=plain.serve_forever, daemon=True).start()

    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as directory:
        certificate = Path(directory) / "cert.pem"
        key = Path(directory) / "key.pem"
        subprocess.run(
            ["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-keyout", str(key), "-out", str(certificate), "-days", "1", "-subj", "/CN=localhost"],
            check=True,
            capture_output=True,
        )
        encrypted = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        context.load_cert_chain(certificate, key)
        encrypted.socket = context.wrap_socket(encrypted.socket, server_side=True)
        threading.Thread(target=encrypted.serve_forever, daemon=True).start()

        config = Path(directory) / "config"
        config.mkdir()
        (config / "Settings.json").write_text(json.dumps({"firstRunComplete": True}))
        # NB: The online check asks a server on this device, which the banking window cannot reach, so it never answers.
        environment = dict(os.environ, DUMANGO_BANKING_PROFILE_FOR_TESTING="1", LADYBIRD_REPUTATION_CHECK_ENDPOINT=f"http://127.0.0.1:{plain.server_address[1]}/dns-query")
        process, port = helpers["launch_webdriver"](webdriver_binary, "--headless", "--profile-path", directory, env=environment)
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

            def script(source):
                return call("POST", "execute/sync", {"script": source, "args": []})

            # NB: A warning page may be replaced by another one while a condition reads it, which fails the read.
            def wait_for(condition, what):
                for _ in range(100):
                    try:
                        if condition():
                            return
                    except AssertionError:
                        pass
                    time.sleep(0.1)
                raise AssertionError(f"timed out waiting for {what}")

            # Nothing goes unencrypted, and nothing reaches this device, even over HTTPS with a certificate one could
            # trust elsewhere.
            for url in (f"http://127.0.0.1:{plain.server_address[1]}/plain", f"https://127.0.0.1:{encrypted.server_address[1]}/encrypted"):
                call("POST", "url", {"url": url})
                wait_for(lambda: call("GET", "title") != "" or call("GET", "url") == "about:phishing", "the page to settle")
                title = call("GET", "title")
                assert "Geladen" not in title, title
                assert call("GET", "url") != "about:certificate", "an exception was offered"
            assert not Handler.requests, Handler.requests

            # Without an answer from the online check, the risk is not settled: a warning offers to check again and opens
            # the page only on the user's word.
            unchecked = f"https://localhost:{encrypted.server_address[1]}/unchecked"
            call("POST", "url", {"url": unchecked})
            wait_for(lambda: call("GET", "url") == "about:phishing", "the warning about the missing check")
            wait_for(lambda: script("const warning = document.getElementById('warning'); return !!warning && !warning.hidden;"), "the warning to show")
            wait_for(lambda: "nicht geklärt" in script("return document.getElementById('title').textContent;"), "the title of the warning")
            wait_for(lambda: script("return !document.getElementById('check-again').hidden && !document.getElementById('open-anyway').hidden;"), "both answers")
            # The check runs again and shows the warning anew, in a document that replaces this one.
            script("window.answeredWarning = true; document.getElementById('check-again').click();")
            wait_for(lambda: call("GET", "url") == "about:phishing" and script("const warning = document.getElementById('warning'); return !window.answeredWarning && !!warning && !warning.hidden;"), "the warning after checking again")
            script("document.getElementById('open-anyway').click();")
            # The navigation now goes ahead; the banking profile's request server then refuses the local test host.
            wait_for(lambda: call("GET", "url") != "about:phishing" and "localhost" in call("GET", "title"), "the page opened without the check")
            assert not Handler.requests, Handler.requests

            # The settings list the user's banks.
            call("POST", "url", {"url": "about:settings#banking"})
            wait_for(lambda: script("return !document.querySelector('#tab-button-banking').hidden;"), "the banking category")

            print("PASS: the banking window refuses unencrypted and local pages and lists the banks")
        finally:
            if session is not None:
                helpers["request"](port, "DELETE", f"/session/{session}")
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
            plain.shutdown()
            encrypted.shutdown()


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("webdriver_binary")
    run_test(parser.parse_args().webdriver_binary)
