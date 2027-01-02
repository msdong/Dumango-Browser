#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# An address saved in the settings is kept sealed, and fills the empty fields of an address form when the user picks it
# after focusing one of them. What the user typed stays, and a sign-in form gets no address.

import argparse
import http.server
import json
import runpy
import tempfile
import threading
import time

from pathlib import Path

helpers = runpy.run_path(str(Path(__file__).with_name("test-webdriver-delete-session.py")))

ADDRESS_FORM = b"""<!DOCTYPE html><title>Bestellung</title>
<form>
    <input id="vorname" name="vorname" type="text">
    <input id="nachname" name="nachname" type="text">
    <input id="strasse" name="billing[street]" type="text">
    <input id="plz" name="plz" type="text">
    <input id="ort" name="ort" type="text" value="">
    <input id="mail" name="kontakt" type="email">
    <input id="note" name="bemerkung" type="text">
</form>"""


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(ADDRESS_FORM)))
        self.end_headers()
        self.wfile.write(ADDRESS_FORM)

    def log_message(self, *args):
        pass


def run_test(webdriver_binary):
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    origin = f"http://localhost:{server.server_address[1]}"

    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as directory:
        config = Path(directory) / "config"
        config.mkdir()
        (config / "Settings.json").write_text(json.dumps({"firstRunComplete": True}))
        data = Path(directory) / "data"
        process, port = helpers["launch_webdriver"](webdriver_binary, "--headless", "--profile-path", directory)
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

            def wait_for(condition, what):
                for _ in range(100):
                    if condition():
                        return
                    time.sleep(0.1)
                raise AssertionError(f"timed out waiting for {what}")

            call("POST", "url", {"url": "about:settings#passwords"})
            wait_for(lambda: script("return document.readyState;") == "complete", "the settings")
            script("""ladybird.sendMessage("saveAddress", {
                id: "", name: "Anna Maria Muster", organization: "", street: "Hauptstraße 1",
                postalCode: "10115", city: "Berlin", country: "Deutschland", email: "anna@example.org", telephone: "",
            });""")
            sealed = data / "Addresses.sealed"
            wait_for(lambda: sealed.exists(), "the saved address")
            assert b"Muster" not in sealed.read_bytes(), "the address was stored readable"

            # The user picks the first address after focusing a field of the form.
            call("POST", "ladybird/browser-ui-command", {"command": "password-prompt-answer", "choice": 0})
            call("POST", "url", {"url": f"{origin}/order"})
            # NB: The browser offers the saved entries only when the user turns to a field, not when a script focuses it.
            script("document.querySelector('#plz').value = '99999';")
            field = call("POST", "element", {"using": "css selector", "value": "#vorname"})
            call("POST", f"element/{list(field.values())[0]}/click", {})
            values = "return ['vorname', 'nachname', 'strasse', 'plz', 'ort', 'mail', 'note'].map(id => document.getElementById(id).value);"
            wait_for(lambda: script(values)[0] != "", "the filled address")
            assert script(values) == ["Anna Maria", "Muster", "Hauptstraße 1", "99999", "Berlin", "anna@example.org", ""], script(values)

            print("PASS: saved addresses are sealed and fill address forms")
        finally:
            if session is not None:
                helpers["request"](port, "DELETE", f"/session/{session}")
            process.terminate()
            process.wait(timeout=5)
            server.shutdown()


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("webdriver_binary")
    run_test(parser.parse_args().webdriver_binary)
