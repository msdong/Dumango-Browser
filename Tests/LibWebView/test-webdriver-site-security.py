#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# The site settings popover shows the certificate of a page that came over a secure connection, and lets the user trust
# for good what nothing else vouches for: a certificate the user accepted, and a site without encryption, whose warning
# then goes away.

import argparse
import base64
import hashlib
import http.server
import json
import os
import runpy
import shutil
import ssl
import subprocess
import tempfile
import threading
import time

from pathlib import Path

helpers = runpy.run_path(str(Path(__file__).with_name("test-webdriver-delete-session.py")))


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        body = b"<!doctype html><title>Geraet im Netz</title><p>Hallo"
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, format, *args):
        pass


def make_certificate(directory):
    key = directory / "key.pem"
    certificate = directory / "certificate.pem"
    subprocess.run(
        [
            "openssl",
            "req",
            "-x509",
            "-newkey",
            "rsa:2048",
            "-nodes",
            "-days",
            "30",
            "-subj",
            "/CN=Testgeraet/O=Dumango Test",
            "-addext",
            "subjectAltName=IP:127.0.0.1,DNS:testgeraet.local",
            "-keyout",
            str(key),
            "-out",
            str(certificate),
        ],
        check=True,
        capture_output=True,
    )
    der = ssl.PEM_cert_to_DER_cert(certificate.read_text())
    return certificate, key, hashlib.sha256(der).hexdigest()


def serve(server):
    threading.Thread(target=server.serve_forever, daemon=True).start()
    return server.server_port


def read_settings(profile):
    path = profile / "config" / "Settings.json"
    return json.loads(path.read_text()) if path.exists() else {}


def wait_for_settings(profile, check, what):
    deadline = time.monotonic() + 10
    while time.monotonic() < deadline:
        if check(read_settings(profile).get("content", {})):
            return
        time.sleep(0.1)
    raise AssertionError(f"the settings never {what}: {read_settings(profile).get('content')}")


def save_picture(state, name):
    # NB: Set SITE_SECURITY_PICTURES to a directory to look at the popover.
    directory = os.environ.get("SITE_SECURITY_PICTURES")
    if directory and "image" in state:
        Path(directory, f"{name}.png").write_bytes(base64.b64decode(state["image"]))
    if directory and "dialogImage" in state:
        Path(directory, f"{name}-details.png").write_bytes(base64.b64decode(state["dialogImage"]))


def run_test(webdriver_binary):
    if shutil.which("openssl") is None:
        print("SKIP: openssl makes the test's certificate, and it is not installed")
        return

    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as directory:
        directory = Path(directory)
        certificate, key, fingerprint = make_certificate(directory)

        https_server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        context.load_cert_chain(certificate, key)
        https_server.socket = context.wrap_socket(https_server.socket, server_side=True)
        https_port = serve(https_server)
        http_server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        http_port = serve(http_server)

        # The certificate was trusted for good before, so the page loads without a warning.
        profile = directory / "profile"
        (profile / "config").mkdir(parents=True)
        secure_site = f"127.0.0.1:{https_port}"
        insecure_site = f"127.0.0.1:{http_port}"
        (profile / "config" / "Settings.json").write_text(
            json.dumps({"content": {"trustedCertificates": {secure_site: fingerprint}}})
        )

        environment = os.environ.copy()
        environment.setdefault("QT_QPA_PLATFORM", "offscreen")
        process, port = helpers["launch_webdriver"](webdriver_binary, "--profile-path", str(profile), env=environment)
        status, payload, raw = helpers["request"](
            port,
            "POST",
            "/session",
            {"capabilities": {"alwaysMatch": {"ladybird:headless": False, "ladybird:enableTestHooks": True}}},
        )
        assert status == 200, raw
        session = payload["value"]["sessionId"]

        def webdriver(method, path, body=None):
            status, payload, raw = helpers["request"](port, method, f"/session/{session}{path}", body)
            assert status == 200, raw
            return payload["value"]

        def security(name=None, **arguments):
            wants_picture = name is not None and bool(os.environ.get("SITE_SECURITY_PICTURES"))
            state = webdriver(
                "POST", "/ladybird/browser-ui-command", {"command": "site-security", "image": wants_picture, "dialogImage": wants_picture, **arguments}
            )
            if name is not None:
                save_picture(state, name)
            return state

        try:
            webdriver("POST", "/url", {"url": f"https://{secure_site}/"})
            assert webdriver("GET", "/title") == "Geraet im Netz", "the trusted certificate was not trusted"

            # The certificate shows with who it was issued to, the names it is valid for and its fingerprint.
            state = security("accepted-certificate")
            assert not state["notSecureWarning"], state
            assert state["heading"] == "Verschlüsselt · Zertifikat akzeptiert", state
            assert state["certificateRow"] == "Zertifikat von dir akzeptiert", state
            assert state["trustRow"] == "Zertifikat dauerhaft vertrauen" and state["trusted"], state
            certificate_summary = state["certificate"]
            assert certificate_summary["subject"] == "Testgeraet", certificate_summary
            assert certificate_summary["organization"] == "Dumango Test", certificate_summary
            assert certificate_summary["issuer"] == "Testgeraet", certificate_summary
            assert certificate_summary["fingerprint"] == fingerprint, certificate_summary
            assert certificate_summary["trustedByException"], certificate_summary
            assert set(certificate_summary["names"]) == {"127.0.0.1", "testgeraet.local"}, certificate_summary
            now = time.time()
            assert certificate_summary["notBefore"] <= now + 60 < certificate_summary["notAfter"], certificate_summary

            # Notifications can be decided for a secure site before the page asks for them. The other permissions show
            # only once the page asked, or the user decided.
            assert state["permissions"] == [{"name": "notifications", "value": "Fragen", "enabled": True}], state

            # The certificate is no longer trusted for good, and then it is again.
            state = security(trust=False)
            assert not state["trusted"], state
            wait_for_settings(profile, lambda content: secure_site not in content.get("trustedCertificates", {}), "forgot the certificate")
            state = security(trust=True)
            assert state["trusted"], state
            wait_for_settings(
                profile,
                lambda content: content.get("trustedCertificates", {}).get(secure_site) == fingerprint,
                "kept the certificate",
            )

            # A site without encryption is warned about until the user marks it trusted.
            webdriver("POST", "/url", {"url": f"http://{insecure_site}/"})
            state = security("insecure")
            assert state["notSecureWarning"], state
            assert state["heading"] == "Verbindung ist nicht sicher", state
            assert "certificateRow" not in state and "certificate" not in state, state
            assert state["trustRow"] == "Als vertrauenswürdig markieren" and not state["trusted"], state
            # A site without encryption cannot show notifications, so it has no row for them.
            assert state["permissions"] == [], state

            state = security("insecure-trusted", trust=True)
            assert not state["notSecureWarning"], state
            assert state["heading"] == "Unverschlüsselt · von dir vertraut", state
            assert state["trusted"], state
            wait_for_settings(
                profile,
                lambda content: content.get("trustedInsecureSites", {}).get(insecure_site) is True,
                "kept the site",
            )

            state = security(trust=False)
            assert state["notSecureWarning"], state
            assert state["heading"] == "Verbindung ist nicht sicher", state
            wait_for_settings(
                profile, lambda content: insecure_site not in content.get("trustedInsecureSites", {}), "forgot the site"
            )
        finally:
            try:
                helpers["request"](port, "DELETE", f"/session/{session}")
            finally:
                process.terminate()
                try:
                    process.wait(timeout=10)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait()
                https_server.shutdown()
                http_server.shutdown()

    print("PASS: the site settings show the certificate, and trust what the user marked trusted for good")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("webdriver_binary")
    run_test(parser.parse_args().webdriver_binary)
