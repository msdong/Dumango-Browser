#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# The password manager offers to save the password a sign-in form is submitted with, keeps it sealed, fills it in when
# the user picks the account, never saves for a site the user excluded, and lists the sign-ins in the settings, where a
# master password can protect them.

import argparse
import base64
import os
import http.server
import json
import runpy
import subprocess
import tempfile
import threading
import time

from pathlib import Path

helpers = runpy.run_path(str(Path(__file__).with_name("test-webdriver-delete-session.py")))

LOGIN = b"""<!DOCTYPE html><title>Anmelden</title>
<form action="/welcome" method="post">
    <input id="username" name="username" type="text" autocomplete="username">
    <input id="password" name="password" type="password">
    <button>Anmelden</button>
</form>"""
WELCOME = b"<!DOCTYPE html><title>Willkommen</title><p>Willkommen</p>"
SIGN_UP = b"""<!DOCTYPE html><title>Registrieren</title>
<form action="/welcome" method="post">
    <input id="new-username" name="username" type="text" autocomplete="username">
    <input id="new-password" name="password" type="password" autocomplete="new-password">
    <input id="confirm-password" name="confirm" type="password" autocomplete="new-password">
    <button>Registrieren</button>
</form>"""
# A sign-in form like that of Gitea and Forgejo: the account's field is focused as the page loads and names no
# autocomplete value, and the page's address carries a query.
AUTOFOCUS_LOGIN = b"""<!DOCTYPE html><title>Anmelden</title>
<form action="/welcome" method="post">
    <input id="user_name" type="text" name="user_name" value="" autofocus required autocorrect="off" autocapitalize="none">
    <input id="password" name="password" type="password" value="" autocomplete="current-password" required>
    <button>Anmelden</button>
</form>"""

# A page that signs in with script: it cancels the submission, sends the form with fetch() and shows the result itself.
SPA_LOGIN = b"""<!DOCTYPE html><title>Anmelden</title>
<form id="form">
    <input id="username" name="username" type="text" autocomplete="username">
    <input id="password" name="password" type="password">
    <button>Anmelden</button>
</form>
<script>
document.querySelector("#form").addEventListener("submit", async event => {
    event.preventDefault();
    await fetch("/api/login", { method: "POST", body: new FormData(event.target) });
    document.title = "Willkommen";
});
</script>"""


# A page that signs in with script and no form: a button sends the fields and the page takes them away when it is done.
FORMLESS_LOGIN = b"""<!DOCTYPE html><title>Anmelden</title>
<div id="login">
    <input id="username" type="text" autocomplete="username">
    <input id="password" type="password">
    <button id="go">Anmelden</button>
</div>
<script>
document.querySelector("#go").addEventListener("click", async () => {
    await fetch("/api/login", { method: "POST", body: document.querySelector("#password").value });
    document.querySelector("#login").remove();
    document.title = "Willkommen";
});
</script>"""


# A page that only redraws its fields: the new ones keep what was typed.
REDRAW = b"""<!DOCTYPE html><title>Anmelden</title>
<div id="login">
    <input id="username" type="text" autocomplete="username">
    <input id="password" type="password">
</div>
<button id="redraw">Neu zeichnen</button>
<script>
document.querySelector("#redraw").addEventListener("click", () => {
    const old = document.querySelector("#login");
    old.replaceWith(old.cloneNode(true));
    document.title = "Neu gezeichnet";
});
</script>"""


class Handler(http.server.BaseHTTPRequestHandler):
    def respond(self, body):
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        if self.path.startswith("/redraw"):
            self.respond(REDRAW)
            return
        if self.path.startswith("/formless"):
            self.respond(FORMLESS_LOGIN)
            return
        if self.path.startswith("/spa"):
            self.respond(SPA_LOGIN)
            return
        if self.path.startswith("/user/login"):
            self.respond(AUTOFOCUS_LOGIN)
            return
        if self.path.startswith("/signup"):
            self.respond(SIGN_UP)
            return
        self.respond(WELCOME if self.path.startswith("/welcome") else LOGIN)

    def do_POST(self):
        self.rfile.read(int(self.headers.get("Content-Length", 0)))
        self.respond(WELCOME)

    def log_message(self, *args):
        pass


SIGN_IN = """
    const [username, password] = arguments;
    document.querySelector("#username").value = username;
    document.querySelector("#password").value = password;
    document.querySelector("form").requestSubmit();
"""


def run_test(webdriver_binary):
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    origin = f"http://localhost:{server.server_address[1]}"
    # NB: The user excludes the first origin from saving passwords on the way, so what saving needs takes another one.
    other_origin = f"http://127.0.0.1:{server.server_address[1]}"

    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as directory:
        config = Path(directory) / "config"
        config.mkdir()
        (config / "Settings.json").write_text(json.dumps({"firstRunComplete": True}))
        data = Path(directory) / "data"
        downloads = Path(directory) / "downloads"
        downloads.mkdir()
        # NB: A headless browser saves an export to the downloads directory without asking.
        os.environ["XDG_DOWNLOAD_DIR"] = str(downloads)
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

            def answer(choice, text=None, secret=None):
                command = {"command": "password-prompt-answer", "choice": choice}
                if text is not None:
                    command["text"] = text
                if secret is not None:
                    command["secret"] = secret
                return call("POST", "ladybird/browser-ui-command", command)

            def wait_for(condition, what):
                for _ in range(100):
                    if condition():
                        return
                    time.sleep(0.1)
                raise AssertionError(f"timed out waiting for {what}")

            def sign_in(username, password):
                call("POST", "url", {"url": f"{origin}/login"})
                script(SIGN_IN, username, password)
                wait_for(lambda: script("return document.title;") == "Willkommen", "the signed-in page")

            # The user declines: nothing is saved.
            answer(None)
            sign_in("anna", "Geheimnis 1")
            time.sleep(0.3)
            assert answer(None)["passwords"] == 0

            # The user agrees: the sign-in is kept, its password sealed.
            answer(0)
            sign_in("anna", "Geheimnis 1")
            wait_for(lambda: answer(0)["passwords"] == 1, "the saved password")
            saved = (data / "Passwords.json").read_text()
            assert "anna" in saved and "Geheimnis" not in saved, saved
            assert (data / "Passwords.json").stat().st_mode & 0o077 == 0
            # Saved without a master password, the first password brings the offer of one, once.
            assert json.loads((config / "Settings.json").read_text()).get("masterPasswordOffered") is True

            # With the one sign-in saved for the origin, the form is filled in as the page loads, without a click.
            call("POST", "url", {"url": f"{origin}/login"})
            filled = "return [document.querySelector('#username').value, document.querySelector('#password').value];"
            wait_for(lambda: script(filled) == ["anna", "Geheimnis 1"], "the filled-in form")

            # So is a form whose account field has the focus as the page loads, at an address with a query.
            call("POST", "url", {"url": f"{origin}/user/login?redirect_to=%2fanna"})
            autofocus_filled = "return [document.querySelector('#user_name').value, document.querySelector('#password').value];"
            wait_for(lambda: script(autofocus_filled) == ["anna", "Geheimnis 1"], "the filled-in autofocus form")

            # A page that signs in with script is offered to save the password too.
            answer(0)
            call("POST", "url", {"url": f"{origin}/spa"})
            script(SIGN_IN, "dora", "Geheimnis 4")
            wait_for(lambda: script("return document.title;") == "Willkommen", "the script sign-in")
            wait_for(lambda: answer(0)["passwords"] == 2, "the password of the script sign-in")

            # With two sign-ins for the site, a click into the account field that had the focus already offers them.
            call("POST", "url", {"url": f"{origin}/user/login?redirect_to=%2fanna"})
            wait_for(lambda: script("return document.activeElement && document.activeElement.id;") == "user_name", "the focused account field")
            # NB: The sign-in saved or used last comes first: the one of the script sign-in.
            answer(0)
            field = call("POST", "element", {"using": "css selector", "value": "#user_name"})
            call("POST", f"element/{list(field.values())[0]}/click", {})
            wait_for(lambda: script(autofocus_filled) == ["dora", "Geheimnis 4"], "the chosen sign-in")

            # A site the user never wants passwords saved for is left alone.
            answer(1)
            sign_in("ben", "Geheimnis 2")
            wait_for(lambda: answer(1)["neverSaved"] == 1, "the excluded site")
            answer(0)
            sign_in("carla", "Geheimnis 3")
            time.sleep(0.3)
            assert answer(0)["passwords"] == 2

            # The button in the privacy settings opens the passwords.
            call("POST", "url", {"url": "about:settings#privacy"})
            wait_for(lambda: script("return !!document.querySelector('#passwords-settings');"), "the privacy settings")
            script("document.querySelector('#passwords-settings').click();")
            wait_for(lambda: script("return !document.querySelector('#tab-passwords').hidden;"), "the passwords category")

            # The settings list the sign-in and set a master password, which seals the keys.
            call("POST", "url", {"url": "about:settings#passwords"})
            row = "document.querySelector('#passwords-list .dialog-list-item')"
            wait_for(lambda: script(f"return !!{row};"), "the settings row")
            text = script(f"return {row}.textContent;")
            assert "localhost" in text and "anna" in text and "Geheimnis" not in text, text
            assert script(f"return !!{row}.querySelector('.site-tile');")
            assert script("return document.querySelector('#passwords-count').textContent;") == "2"
            assert script("return document.querySelector('#passwords-more').hidden;")

            if os.environ.get("DUMANGO_SCREENSHOT_DIRECTORY"):
                screenshot = call("GET", "screenshot")
                Path(os.environ["DUMANGO_SCREENSHOT_DIRECTORY"], "passwords-tab.png").write_bytes(base64.b64decode(screenshot))

            # A sign-in is edited in place: its account's name changes, and its password stays when the field is left as it is.
            script(f"{row}.querySelector('button[aria-label=\"Anmeldung bearbeiten\"]').click();")
            wait_for(lambda: script("return !!document.querySelector('.password-edit');"), "the edit form")
            wait_for(lambda: script("return document.querySelector('.password-edit input[type=password]').value === 'Geheimnis 1';"), "the password in the form")
            script("document.querySelector('.password-edit input[type=text]').value = 'anna.neu'; document.querySelector('.password-edit').requestSubmit();")
            wait_for(lambda: "anna.neu" in (data / "Passwords.json").read_text(), "the edited sign-in")
            wait_for(lambda: not script("return !!document.querySelector('.password-edit');"), "the edit form to close")

            # The sign-ins export to Bitwarden's password-protected format, which opens again with its password.
            export = """const [format, password] = arguments;
                const select = document.querySelector('#passwords-export-format');
                select.value = format; select.dispatchEvent(new Event('change'));
                document.querySelector('#passwords-export-input').value = password;
                document.querySelector('#passwords-export-repeat').value = password;
                document.querySelector('#passwords-export-form').requestSubmit();"""
            hint = "return document.querySelector('#passwords-transfer-hint').textContent;"
            script(export, "bitwarden", "ein langes Datei-Passwort")
            wait_for(lambda: "gespeichert als" in script(hint), "the Bitwarden export")
            exported = next(downloads.glob("*-bitwarden.json"))
            content = json.loads(exported.read_text())
            assert content["encrypted"] and content["passwordProtected"] and content["kdfType"] == 1, content
            assert "anna" not in exported.read_text() and "Geheimnis" not in exported.read_text()
            assert exported.stat().st_mode & 0o077 == 0

            # CSV is not written without the confirmation that it is not encrypted, and then neutralises formulas.
            script(export, "csv", "")
            wait_for(lambda: "bestätige zuerst" in script(hint), "the CSV confirmation")
            assert not list(downloads.glob("*.csv"))
            assert not script("return document.querySelector('#passwords-export-csv-warning').hidden;")
            script("document.querySelector('#passwords-export-csv-confirm').checked = true; document.querySelector('#passwords-export-form').requestSubmit();")
            wait_for(lambda: "UNVERSCHLÜSSELT" in script(hint), "the CSV export")
            csv = next(downloads.glob("*-UNVERSCHLUESSELT.csv")).read_text()
            assert csv.startswith("name,url,username,password") and "anna.neu" in csv, csv

            # With the key in a file only, the settings warn and offer a master password, whose strength they show.
            assert not script("return document.querySelector('#passwords-protection-warning').hidden;")
            strength = """const input = document.querySelector('#master-password-input'); input.value = arguments[0];
                input.dispatchEvent(new Event('input')); return document.querySelector('#master-password-strength-label').textContent;"""
            assert script(strength, "passwort123") == "Sehr schwach"
            assert script(strength, "Sonne-Mond-7-Sterne-Meer") == "Stark"
            script(
                """
                document.querySelector('#master-password-input').value = 'ein langes Master-Passwort';
                document.querySelector('#master-password-repeat').value = 'ein langes Master-Passwort';
                document.querySelector('#master-password-form').requestSubmit();
                """
            )
            wait_for(lambda: (data / "MasterPassword.json").exists(), "the master password")
            wait_for(lambda: script("return document.querySelector('#passwords-protection-warning').hidden;"), "the warning to go")
            assert (data / "Passwords.key").stat().st_size > 32
            assert (data / "Passkeys.key").stat().st_size > 32
            # The change went through whole, so its journal is gone again.
            assert not (data / "SecretsChange").exists()

            # A revealed password goes from the page as soon as the passwords lock.
            reveal = f"{row}.querySelector('button[aria-label=\"Passwort anzeigen\"]').click();"
            script(reveal)
            wait_for(lambda: "Geheimnis" in script(f"return {row}.textContent;"), "the revealed password")
            assert call("POST", "ladybird/browser-ui-command", {"command": "lock-secrets"}) is True
            wait_for(lambda: "Geheimnis" not in script(f"return {row}.textContent;"), "the password to be hidden")

            # NB: The browser offers entries only when the user turns to a field, not when a script focuses it.
            def click_field(selector):
                field = call("POST", "element", {"using": "css selector", "value": selector})
                call("POST", f"element/{list(field.values())[0]}/click", {})

            # A field for a new password gets a strong one offered, which fills it and its confirmation.
            answer(0)
            call("POST", "url", {"url": f"{other_origin}/signup"})
            click_field("#new-password")
            generated = "return [document.querySelector('#new-password').value, document.querySelector('#confirm-password').value];"
            wait_for(lambda: script(generated)[0] != "", "the suggested password")
            first, confirmation = script(generated)
            assert first == confirmation and len(first) == 20, (first, confirmation)
            assert any(c.islower() for c in first) and any(c.isupper() for c in first) and any(c.isdigit() for c in first), first
            call("POST", "url", {"url": f"{other_origin}/signup"})
            click_field("#new-password")
            wait_for(lambda: script(generated)[0] != "", "a second suggested password")
            suggested = script(generated)[0]
            assert suggested != first, "the browser suggested the same password twice"

            # The suggested password is saved as the form is sent with it, without the question, once the passwords are
            # unlocked.
            answer(0, "ein langes Master-Passwort")
            script("document.querySelector('#new-username').value = 'erik'; document.querySelector('form').requestSubmit();")
            wait_for(lambda: script("return document.title;") == "Willkommen", "the signed-up page")
            wait_for(lambda: answer(0, "ein langes Master-Passwort")["passwords"] == 3, "the saved suggested password")
            assert "erik" in (data / "Passwords.json").read_text()
            assert suggested not in (data / "Passwords.json").read_text()

            # A site with no suggestion to keep gets none: the excluded one.
            answer(0)
            call("POST", "url", {"url": f"{origin}/signup"})
            click_field("#new-password")
            time.sleep(0.5)
            assert script(generated)[0] == "", "the browser suggested a password it would not keep"

            # The user corrects the account's name and the password in the offer before saving.
            answer(0, "frieda.k", "Geheimnis 6")
            call("POST", "url", {"url": f"{other_origin}/login"})
            script(SIGN_IN, "frieda", "Geheimnis 5")
            wait_for(lambda: script("return document.title;") == "Willkommen", "the second site's signed-in page")
            wait_for(lambda: answer(0, "frieda.k", "Geheimnis 6")["passwords"] == 4, "the corrected sign-in")
            saved = (data / "Passwords.json").read_text()
            assert "frieda.k" in saved and '"frieda"' not in saved, saved

            # A page that signs in with no form is offered to save the password the user typed once it takes the fields
            # away.
            # NB: The browser offers the site's saved account as each field gets the focus. Nothing is picked while the user
            #     types, as a pick that arrives in between replaces what was typed.
            answer(None)
            call("POST", "url", {"url": f"{other_origin}/formless"})
            for selector, text in (("#username", "gerd"), ("#password", "Geheimnis 7")):
                field = call("POST", "element", {"using": "css selector", "value": selector})
                element = list(field.values())[0]
                call("POST", f"element/{element}/clear", {})
                call("POST", f"element/{element}/value", {"text": text})
            assert script("return [document.querySelector('#username').value, document.querySelector('#password').value];") == ["gerd", "Geheimnis 7"]
            answer(0)
            button = call("POST", "element", {"using": "css selector", "value": "#go"})
            call("POST", f"element/{list(button.values())[0]}/click", {})
            wait_for(lambda: script("return document.title;") == "Willkommen", "the formless sign-in")
            wait_for(lambda: answer(0)["passwords"] == 5, "the password of the formless sign-in")
            assert "gerd" in (data / "Passwords.json").read_text()

            # A page that only redraws the fields, with what was typed in them, is no sign-in.
            answer(None)
            call("POST", "url", {"url": f"{other_origin}/redraw"})
            for selector, text in (("#username", "hanna"), ("#password", "Geheimnis 8")):
                field = call("POST", "element", {"using": "css selector", "value": selector})
                call("POST", f"element/{list(field.values())[0]}/value", {"text": text})
            answer(0)
            button = call("POST", "element", {"using": "css selector", "value": "#redraw"})
            call("POST", f"element/{list(button.values())[0]}/click", {})
            wait_for(lambda: script("return document.title;") == "Neu gezeichnet", "the redrawn fields")
            time.sleep(1)
            assert answer(0)["passwords"] == 5

            print("PASS: passwords are saved, filled in and protected by the master password")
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
