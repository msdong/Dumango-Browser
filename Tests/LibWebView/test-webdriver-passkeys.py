#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# A site creates a passkey with navigator.credentials.create() and signs in with navigator.credentials.get(). The
# signature verifies with the public key the site got, the user can decline, and a passkey the site lists as excluded
# is not created twice. A page waiting with conditional mediation gets the passkey the user picks in the autofill of
# its field, and a prompt of the page's own ends the waiting request.

import argparse
import http.server
import json
import runpy
import subprocess
import tempfile
import threading
import time

from pathlib import Path

helpers = runpy.run_path(str(Path(__file__).with_name("test-webdriver-delete-session.py")))


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        body = b"<!DOCTYPE html><title>Passkeys</title><p>Passkeys</p><input id=user autocomplete=\"username webauthn\">"
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


CREATE = """
    const [userId, excluded, done] = arguments;
    const options = {
        publicKey: {
            rp: { name: "Testseite" },
            user: { id: new TextEncoder().encode(userId), name: "erika@example.com", displayName: "Erika" },
            challenge: new Uint8Array([1, 2, 3, 4]),
            pubKeyCredParams: [{ type: "public-key", alg: -7 }],
            excludeCredentials: excluded.map(id => ({ type: "public-key", id: Uint8Array.from(atob(id), c => c.charCodeAt(0)) })),
        },
    };
    navigator.credentials.create(options).then(credential => {
        const clientData = JSON.parse(new TextDecoder().decode(credential.response.clientDataJSON));
        const rawId = btoa(String.fromCharCode(...new Uint8Array(credential.rawId)));
        done({
            type: credential.type,
            id: credential.id,
            rawId,
            attachment: credential.authenticatorAttachment,
            algorithm: credential.response.getPublicKeyAlgorithm(),
            transports: credential.response.getTransports(),
            clientData,
            publicKey: btoa(String.fromCharCode(...new Uint8Array(credential.response.getPublicKey()))),
            isAttestation: credential.response instanceof AuthenticatorAttestationResponse,
        });
    }, error => done({ error: error.name }));
"""

GET = """
    const [rawId, publicKey, done] = arguments;
    const toBytes = text => Uint8Array.from(atob(text), c => c.charCodeAt(0));
    // A DER ECDSA signature as the 64 bytes r || s that WebCrypto verifies.
    function rawSignature(der) {
        let offset = 2;
        const parts = [];
        for (let i = 0; i < 2; ++i) {
            const length = der[offset + 1];
            let value = der.slice(offset + 2, offset + 2 + length);
            offset += 2 + length;
            while (value.length > 32 && value[0] === 0) value = value.slice(1);
            const padded = new Uint8Array(32);
            padded.set(value, 32 - value.length);
            parts.push(padded);
        }
        const raw = new Uint8Array(64);
        raw.set(parts[0], 0);
        raw.set(parts[1], 32);
        return raw;
    }
    navigator.credentials.get({
        publicKey: {
            challenge: new Uint8Array([9, 8, 7]),
            allowCredentials: rawId ? [{ type: "public-key", id: toBytes(rawId) }] : [],
        },
    }).then(async credential => {
        const response = credential.response;
        const clientDataHash = await crypto.subtle.digest("SHA-256", response.clientDataJSON);
        const signed = new Uint8Array(response.authenticatorData.byteLength + 32);
        signed.set(new Uint8Array(response.authenticatorData), 0);
        signed.set(new Uint8Array(clientDataHash), response.authenticatorData.byteLength);
        const key = await crypto.subtle.importKey("spki", toBytes(publicKey), { name: "ECDSA", namedCurve: "P-256" }, false, ["verify"]);
        const valid = await crypto.subtle.verify({ name: "ECDSA", hash: "SHA-256" }, key, rawSignature(new Uint8Array(response.signature)), signed);
        done({
            type: JSON.parse(new TextDecoder().decode(response.clientDataJSON)).type,
            userHandle: new TextDecoder().decode(response.userHandle),
            valid,
            isAssertion: response instanceof AuthenticatorAssertionResponse,
            flags: new Uint8Array(response.authenticatorData)[32],
        });
    }, error => done({ error: error.name }));
"""

# A site waits for a passkey picked in the autofill of its field.
CONDITIONAL = """
    const done = arguments[0];
    window.conditionalResult = null;
    navigator.credentials.get({ mediation: "conditional", publicKey: { challenge: new Uint8Array([4, 4, 4]) } }).then(
        credential => { window.conditionalResult = { userHandle: new TextDecoder().decode(credential.response.userHandle) }; },
        error => { window.conditionalResult = { error: error.name }; });
    Promise.all([PublicKeyCredential.isConditionalMediationAvailable(), PublicKeyCredential.getClientCapabilities()])
        .then(([available, capabilities]) => done({ available, conditionalGet: capabilities.conditionalGet }));
"""

# A site that wants the user verified, or names another site as the relying party.
GET_WITH = """
    const [options, done] = arguments;
    navigator.credentials.get({ publicKey: { challenge: new Uint8Array([5, 6, 7]), ...options } })
        .then(() => done({ ok: true }), error => done({ error: error.name }));
"""


def run_test(webdriver_binary):
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    origin = f"http://localhost:{server.server_address[1]}"

    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as directory:
        config = Path(directory) / "config"
        config.mkdir()
        (config / "Settings.json").write_text(json.dumps({"firstRunComplete": True}))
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

            def run(source, *args):
                return call("POST", "execute/async", {"script": source, "args": list(args)})

            def answer(choice):
                return call("POST", "ladybird/browser-ui-command", {"command": "passkey-prompt-answer", "choice": choice})

            call("POST", "url", {"url": f"{origin}/"})

            # Without an answer, no one agrees, and nothing is created.
            answer(None)
            assert run(CREATE, "user-1", []) == {"error": "NotAllowedError"}

            # The user agrees: the site gets a passkey of the browser's own authenticator.
            assert answer(0)["passkeys"] == 0
            created = run(CREATE, "user-1", [])
            assert "error" not in created, created
            assert created["type"] == "public-key" and created["isAttestation"], created
            assert created["attachment"] == "platform" and created["transports"] == ["internal"], created
            assert created["algorithm"] == -7, created
            assert created["clientData"]["type"] == "webauthn.create", created
            assert created["clientData"]["challenge"] == "AQIDBA", created
            assert created["clientData"]["origin"] == origin, created
            assert answer(0)["passkeys"] == 1

            # A passkey the site already has for the account is not created again.
            assert run(CREATE, "user-1", [created["rawId"]]) == {"error": "InvalidStateError"}

            # Signing in signs what the site can verify with the public key.
            signed_in = run(GET, created["rawId"], created["publicKey"])
            # The user confirmed, but no system checked who the user is: present, not verified.
            assert signed_in == {"type": "webauthn.get", "userHandle": "user-1", "valid": True, "isAssertion": True, "flags": 0x01}, signed_in

            # A site that requires a verified user gets nothing without a check by the system.
            assert run(GET_WITH, {"userVerification": "required"}) == {"error": "NotAllowedError"}
            # A page cannot sign in for another site.
            assert run(GET_WITH, {"rpId": "example.com"}) == {"error": "SecurityError"}

            # A discoverable passkey is found without the site naming it.
            signed_in = run(GET, None, created["publicKey"])
            assert signed_in["valid"], signed_in

            # The user can decline to sign in.
            answer(None)
            assert run(GET, created["rawId"], created["publicKey"]) == {"error": "NotAllowedError"}

            # Conditional mediation: nothing is asked until the user focuses the field and picks the passkey there.
            def password_answer(choice):
                return call("POST", "ladybird/browser-ui-command", {"command": "password-prompt-answer", "choice": choice})

            def conditional_result():
                for _ in range(100):
                    result = call("POST", "execute/sync", {"script": "return window.conditionalResult;", "args": []})
                    if result is not None:
                        return result
                    time.sleep(0.1)
                return None

            assert run(CONDITIONAL) == {"available": True, "conditionalGet": True}
            time.sleep(0.5)
            assert call("POST", "execute/sync", {"script": "return window.conditionalResult;", "args": []}) is None
            password_answer(0)
            answer(0)
            # NB: The browser offers the passkeys only when the user turns to the field, not when a script focuses it.
            field = call("POST", "element", {"using": "css selector", "value": "#user"})
            call("POST", f"element/{list(field.values())[0]}/click", {})
            assert conditional_result() == {"userHandle": "user-1"}

            # A prompt the page asks for itself ends a waiting conditional request.
            call("POST", "execute/sync", {"script": "document.getElementById('user').blur();", "args": []})
            run(CONDITIONAL)
            assert run(GET, None, created["publicKey"])["valid"]
            assert conditional_result() == {"error": "AbortError"}

            # The passkey is kept with the profile, its private key sealed.
            saved = json.loads((Path(directory) / "data" / "Passkeys.json").read_text())
            assert len(saved["passkeys"]) == 1 and saved["passkeys"][0]["rpId"] == "localhost", saved
            assert (Path(directory) / "data" / "Passkeys.key").stat().st_mode & 0o077 == 0

            # The settings list the passkey, and delete it after a second click.
            call("POST", "url", {"url": "about:settings#passwords"})
            row = "document.querySelector('#passkeys-list [data-id]')"
            for _ in range(100):
                if call("POST", "execute/sync", {"script": f"return !!{row};", "args": []}):
                    break
                time.sleep(0.1)
            text = call("POST", "execute/sync", {"script": f"return {row}.textContent;", "args": []})
            assert "localhost" in text and "Erika (erika@example.com)" in text, text
            call("POST", "execute/sync", {"script": f"{row}.querySelector('button:last-of-type').click(); {row}.querySelector('button:last-of-type').click();", "args": []})
            for _ in range(100):
                if not json.loads((Path(directory) / "data" / "Passkeys.json").read_text())["passkeys"]:
                    break
                time.sleep(0.1)
            assert not json.loads((Path(directory) / "data" / "Passkeys.json").read_text())["passkeys"]

            print("PASS: passkeys are created, used to sign in and kept with the profile")
        finally:
            if session is not None:
                helpers["request"](port, "DELETE", f"/session/{session}")
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
            server.shutdown()


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("webdriver_binary")
    run_test(parser.parse_args().webdriver_binary)
