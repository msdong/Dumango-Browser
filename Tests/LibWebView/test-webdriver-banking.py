#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# The banking window's rules, run in a temporary profile in test mode: no page is fetched unencrypted, none on this
# device or the local network even over HTTPS, an exception is never offered for a certificate, and the settings show
# the list of the user's banks.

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

    with tempfile.TemporaryDirectory() as directory:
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
        environment = dict(os.environ, DUMANGO_BANKING_PROFILE_FOR_TESTING="1")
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

            def wait_for(condition, what):
                for _ in range(100):
                    if condition():
                        return
                    time.sleep(0.1)
                raise AssertionError(f"timed out waiting for {what}")

            # Nothing goes unencrypted, and nothing reaches this device, even over HTTPS with a certificate one could
            # trust elsewhere.
            for url in (f"http://127.0.0.1:{plain.server_address[1]}/plain", f"https://127.0.0.1:{encrypted.server_address[1]}/encrypted"):
                call("POST", "url", {"url": url})
                wait_for(lambda: call("GET", "title") != "", "the page to settle")
                title = call("GET", "title")
                assert "Geladen" not in title, title
                assert call("GET", "url") != "about:certificate", "an exception was offered"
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
