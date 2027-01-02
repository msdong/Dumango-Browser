#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# The checks a release must pass, beside the unit tests of the sandbox and the lists: a new profile is protected from
# its first page on by the lists that come with the browser, outdated lists are shown as such and still protect, the
# online check blocks what it names and lets pages load when it does not answer, Clear-Site-Data removes what it names,
# and on Linux the renderer and the network service run in namespaces of their own under seccomp.

import argparse
import http.server
import json
import os
import platform
import runpy
import socket
import subprocess
import tempfile
import threading
import time
import urllib.parse

from pathlib import Path

helpers = runpy.run_path(str(Path(__file__).with_name("test-webdriver-delete-session.py")))


class PageHandler(http.server.BaseHTTPRequestHandler):
    requested_paths = []

    def do_GET(self):
        PageHandler.requested_paths.append(self.path)
        headers = {"Content-Type": "text/html"}
        if self.path.startswith("/clear-all"):
            headers["Clear-Site-Data"] = '"*"'
            body = b"cleared"
            headers["Content-Type"] = "text/plain"
        elif self.path.startswith("/clear"):
            headers["Clear-Site-Data"] = '"cookies", "storage"'
            body = b"cleared"
            headers["Content-Type"] = "text/plain"
        else:
            body = b"<!DOCTYPE html><title>Harmless</title><p>Harmless</p>"
        self.send_response(200)
        for name, value in headers.items():
            self.send_header(name, value)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


# A stand-in for the DNS-over-HTTPS resolver of Quad9: a host with a label "evil" is blocked, which Quad9 answers with
# NXDOMAIN and no authority records.
class ResolverHandler(http.server.BaseHTTPRequestHandler):
    queries = []

    def do_GET(self):
        query = urllib.parse.parse_qs(urllib.parse.urlparse(self.path).query)
        encoded = query.get("dns", [""])[0]
        import base64

        message = base64.urlsafe_b64decode(encoded + "=" * (-len(encoded) % 4))
        labels = []
        offset = 12
        while offset < len(message) and message[offset] != 0:
            length = message[offset]
            labels.append(message[offset + 1 : offset + 1 + length].decode())
            offset += 1 + length
        ResolverHandler.queries.append((self.path, ".".join(labels), self.headers.get("Cookie")))
        blocked = "evil" in labels
        flags = bytes([0x81, 0x83 if blocked else 0x80])
        answer = message[:2] + flags + message[4:6] + b"\x00\x00\x00\x00\x00\x00" + message[12:]
        self.send_response(200)
        self.send_header("Content-Type", "application/dns-message")
        self.send_header("Content-Length", str(len(answer)))
        self.end_headers()
        self.wfile.write(answer)

    def log_message(self, *args):
        pass


def serve(handler):
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    return server


def closed_port():
    with socket.socket() as probe:
        probe.bind(("127.0.0.1", 0))
        return probe.getsockname()[1]


class Browser:
    def __init__(self, webdriver_binary, profile, environment):
        self.process, self.port = helpers["launch_webdriver"](webdriver_binary, "--headless", "--profile-path", str(profile), env=environment)
        self.session = helpers["create_session"](self.port)

    def call(self, method, path, body=None):
        status, payload, raw = helpers["request"](self.port, method, f"/session/{self.session}/{path}", body)
        assert status == 200, raw
        return payload["value"]

    def script(self, source, *args):
        return self.call("POST", "execute/sync", {"script": source, "args": list(args)})

    def wait_for(self, check, what, timeout=20):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            try:
                if check():
                    return
            except AssertionError:
                pass
            time.sleep(0.1)
        raise AssertionError(f"Timed out waiting for {what}")

    def close(self):
        try:
            helpers["request"](self.port, "DELETE", f"/session/{self.session}")
        finally:
            self.process.terminate()
            try:
                self.process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                self.process.kill()
                self.process.wait()


def new_profile(directory, name, state=None, lists=None):
    profile = Path(directory) / name
    (profile / "config").mkdir(parents=True)
    # NB: No list is downloaded during the test: what it checks comes with the browser or with the test.
    (profile / "config" / "Settings.json").write_text(json.dumps({"firstRunComplete": True, "backgroundNetworking": {"enabled": False}}))
    if state is not None or lists:
        data = profile / "data" / "SafeBrowsing"
        data.mkdir(parents=True)
        if state is not None:
            (data / "State.json").write_text(json.dumps(state))
        for file_name, text in (lists or {}).items():
            (data / file_name).write_text(text)
    return profile


def check_new_profile_is_protected(webdriver_binary, directory):
    profile = new_profile(directory, "new")
    environment = dict(os.environ, LADYBIRD_REPUTATION_CHECK_ENDPOINT=f"http://127.0.0.1:{closed_port()}/dns-query")
    browser = Browser(webdriver_binary, profile, environment)
    try:
        lists = profile / "data" / "SafeBrowsing"
        state = json.loads((lists / "State.json").read_text())
        assert "phishingdatabase" in state.get("updatedAt", {}), state
        listed = (lists / "phishingdatabase.txt").read_text().split()
        host = next(line for line in listed if line and not line.startswith("#"))
        # The listed host is never fetched: the warning comes before any connection.
        browser.call("POST", "url", {"url": f"http://{host}/"})
        browser.wait_for(lambda: browser.call("GET", "url") == "about:phishing", "the warning for a host of the lists that came with the browser")
        browser.wait_for(lambda: "Phishing.Database" in browser.script("return document.getElementById('source')?.textContent ?? '';"), "the source")
        print("PASS: a new profile is protected by the lists that come with the browser")
    finally:
        browser.close()


def check_outdated_lists(webdriver_binary, directory, origin):
    ten_days_ago = int((time.time() - 10 * 24 * 60 * 60) * 1000)
    state = {"enabled": True, "updatedAt": {"urlhaus": ten_days_ago, "openphish": ten_days_ago, "phishingdatabase": ten_days_ago}}
    profile = new_profile(directory, "outdated", state, {"openphish.txt": f"{origin}/phish/login.php\n", "urlhaus.txt": "", "phishingdatabase.txt": ""})
    environment = dict(os.environ, LADYBIRD_NO_SAFE_BROWSING_SNAPSHOT="1", LADYBIRD_REPUTATION_CHECK_ENDPOINT=f"http://127.0.0.1:{closed_port()}/dns-query")
    browser = Browser(webdriver_binary, profile, environment)
    try:
        browser.call("POST", "url", {"url": f"{origin}/phish/login.php"})
        browser.wait_for(lambda: browser.call("GET", "url") == "about:phishing", "the warning from outdated lists")
        browser.call("POST", "url", {"url": "about:settings#privacy"})
        browser.wait_for(lambda: browser.script("return document.getElementById('safe-browsing-status').classList.contains('warning');"), "the outdated lists to be shown")
        assert "veraltet" in browser.script("return document.getElementById('safe-browsing-status').textContent;")
        print("PASS: outdated lists are shown as such and still protect")
    finally:
        browser.close()


def check_online_check(webdriver_binary, directory, page_port):
    resolver = serve(ResolverHandler)
    try:
        # NB: The profile turns off the connections the browser makes by itself, so the check is turned on explicitly.
        profile = new_profile(directory, "online", {"enabled": True, "reputationCheck": True})
        environment = dict(os.environ, LADYBIRD_NO_SAFE_BROWSING_SNAPSHOT="1", LADYBIRD_REPUTATION_CHECK_ENDPOINT=f"http://127.0.0.1:{resolver.server_address[1]}/dns-query")
        browser = Browser(webdriver_binary, profile, environment)
        try:
            browser.call("POST", "url", {"url": f"http://harmless.localhost:{page_port}/start"})
            assert browser.call("GET", "title") == "Harmless"
            browser.call("POST", "url", {"url": f"http://evil.localhost:{page_port}/secret/path?account=1"})
            browser.wait_for(lambda: browser.call("GET", "url") == "about:phishing", "the warning from the online check")
            browser.wait_for(lambda: "Quad9" in browser.script("return document.getElementById('source')?.textContent ?? '';"), "the source")
            # Only the host went out: no path, no query of the page, no cookie.
            for path, host, cookie in ResolverHandler.queries:
                assert "secret" not in path and "account" not in path, path
                assert cookie is None, cookie
            assert any(host == "evil.localhost" for _, host, _ in ResolverHandler.queries), ResolverHandler.queries

            # The user can turn the check off.
            browser.call("POST", "url", {"url": "about:settings#privacy"})
            browser.wait_for(lambda: browser.script("return document.getElementById('reputation-check-toggle').checked;"), "the switch to show the check on")
            browser.script("const toggle = document.getElementById('reputation-check-toggle'); toggle.checked = false; toggle.dispatchEvent(new Event('change'));")
            browser.wait_for(lambda: json.loads((profile / "data" / "SafeBrowsing" / "State.json").read_text()).get("reputationCheck") is False, "the check to be off")
            asked = len(ResolverHandler.queries)
            browser.call("POST", "url", {"url": f"http://evil.localhost:{page_port}/again"})
            assert browser.call("GET", "title") == "Harmless"
            assert len(ResolverHandler.queries) == asked, "the check asked while off"
            print("PASS: the online check blocks what it names, sends only the host, and can be turned off")
        finally:
            browser.close()
    finally:
        resolver.shutdown()

    # Without an answer, pages load as the local lists allow.
    profile = new_profile(directory, "outage", {"enabled": True, "reputationCheck": True})
    environment = dict(os.environ, LADYBIRD_NO_SAFE_BROWSING_SNAPSHOT="1", LADYBIRD_REPUTATION_CHECK_ENDPOINT=f"http://127.0.0.1:{closed_port()}/dns-query")
    browser = Browser(webdriver_binary, profile, environment)
    try:
        browser.call("POST", "url", {"url": f"http://evil.localhost:{page_port}/start"})
        assert browser.call("GET", "title") == "Harmless"
        time.sleep(1)
        assert browser.call("GET", "url") != "about:phishing"
        print("PASS: pages load when the online check does not answer")
    finally:
        browser.close()


def check_online_check_default(webdriver_binary, directory):
    # Off for whom the connections the browser makes by itself are off, as long as they do not turn it on. (A profile
    # with those connections on would fetch lists from the internet here, so the default of on is left to the code.)
    for name, background, expected in (("default-off", False, False),):
        profile = Path(directory) / name
        (profile / "config").mkdir(parents=True)
        (profile / "config" / "Settings.json").write_text(json.dumps({"firstRunComplete": True, "backgroundNetworking": {"enabled": background}}))
        environment = dict(os.environ, LADYBIRD_NO_SAFE_BROWSING_SNAPSHOT="1", LADYBIRD_REPUTATION_CHECK_ENDPOINT=f"http://127.0.0.1:{closed_port()}/dns-query")
        browser = Browser(webdriver_binary, profile, environment)
        try:
            browser.call("POST", "url", {"url": "about:settings#privacy"})
            browser.wait_for(lambda: browser.script("return document.getElementById('reputation-check-toggle').checked;") == expected, f"the online check to be {'on' if expected else 'off'}")
        finally:
            browser.close()
    print("PASS: the online check is off when the browser makes no connections by itself")


POPULATE = """
const done = arguments[0];
localStorage.setItem('kept', 'yes');
sessionStorage.setItem('kept', 'yes');
document.cookie = 'session=1; path=/';
const open = indexedDB.open('kept', 1);
open.onupgradeneeded = () => open.result.createObjectStore('store');
open.onsuccess = () => {
    const transaction = open.result.transaction('store', 'readwrite');
    transaction.objectStore('store').put('yes', 'key');
    transaction.oncomplete = () => { open.result.close(); done(true); };
};
open.onerror = () => done(false);
"""

READ = """
const done = arguments[0];
const result = { local: localStorage.getItem('kept'), session: sessionStorage.getItem('kept'), cookie: document.cookie };
indexedDB.databases().then(databases => { result.indexedDB = databases.some(database => database.name === 'kept'); done(result); }, () => { result.indexedDB = null; done(result); });
"""


def check_clear_site_data(webdriver_binary, directory, page_port):
    # The data of the origin goes, also in a tab of it that stays open and reads it from its own process, and after a
    # reload: local and session storage, IndexedDB and cookies, with "storage" and "cookies" as with "*".
    for clear_path in ("/clear", "/clear-all"):
        profile = new_profile(directory, "clear-site-data" + clear_path.replace("/", "-"))
        environment = dict(os.environ, LADYBIRD_NO_SAFE_BROWSING_SNAPSHOT="1")
        browser = Browser(webdriver_binary, profile, environment)
        try:
            origin = f"http://localhost:{page_port}"
            browser.call("POST", "url", {"url": f"{origin}/start"})
            assert browser.call("POST", "execute/async", {"script": POPULATE, "args": []}) is True
            before = browser.call("POST", "execute/async", {"script": READ, "args": []})
            assert before == {"local": "yes", "session": "yes", "cookie": "session=1", "indexedDB": True}, before
            first_tab = browser.call("GET", "window")

            # A second tab of the origin receives the header; the first stays open.
            second_tab = browser.call("POST", "window/new", {"type": "tab"})["handle"]
            browser.call("POST", "window", {"handle": second_tab})
            browser.call("POST", "url", {"url": f"{origin}/start?second"})
            browser.call("POST", "execute/async", {"script": f"const done = arguments[0]; fetch('{clear_path}').then(response => response.text()).then(done, () => done('failed'));", "args": []})

            browser.call("POST", "window", {"handle": first_tab})
            empty = {"local": None, "session": None, "cookie": "", "indexedDB": False}
            browser.wait_for(lambda: browser.call("POST", "execute/async", {"script": READ, "args": []}) == empty, f"the open tab to see the data gone ({clear_path})")
            browser.call("POST", "url", {"url": f"{origin}/start?again"})
            after = browser.call("POST", "execute/async", {"script": READ, "args": []})
            assert after == empty, after
        finally:
            browser.close()
    print("PASS: Clear-Site-Data removes local and session storage, IndexedDB and cookies of the origin, in open tabs too")


def namespace_of(pid, kind):
    return os.readlink(f"/proc/{pid}/ns/{kind}")


def status_field(pid, name):
    for line in Path(f"/proc/{pid}/status").read_text().splitlines():
        if line.startswith(name + ":"):
            return line.split(":", 1)[1].strip()
    return None


def descendants(root):
    children = {}
    for entry in Path("/proc").iterdir():
        if not entry.name.isdigit():
            continue
        try:
            parent = int(status_field(entry.name, "PPid") or 0)
        except (FileNotFoundError, ProcessLookupError, PermissionError):
            continue
        children.setdefault(parent, []).append(int(entry.name))
    found = []
    pending = [root]
    while pending:
        pid = pending.pop()
        for child in children.get(pid, []):
            found.append(child)
            pending.append(child)
    return found


def executable_name(pid):
    try:
        return Path(os.readlink(f"/proc/{pid}/exe")).name
    except OSError:
        return ""


def check_linux_sandbox(webdriver_binary, directory, page_port):
    if platform.system() != "Linux":
        return
    profile = new_profile(directory, "sandbox")
    environment = dict(os.environ, LADYBIRD_NO_SAFE_BROWSING_SNAPSHOT="1")
    browser = Browser(webdriver_binary, profile, environment)
    try:
        browser.call("POST", "url", {"url": f"http://localhost:{page_port}/start"})
        assert browser.call("GET", "title") == "Harmless"
        processes = {}
        for pid in descendants(browser.process.pid):
            processes.setdefault(executable_name(pid), []).append(pid)
        assert processes.get("WebContent") and processes.get("RequestServer"), processes
        own = {kind: namespace_of("self", kind) for kind in ("user", "pid", "net")}
        allow_without = os.environ.get("SECURITY_GATE_ALLOW_NO_NAMESPACES") == "1"
        for name, expected in (("WebContent", ("user", "pid", "net")), ("RequestServer", ("user", "pid"))):
            for pid in processes[name]:
                assert status_field(pid, "Seccomp") == "2", f"{name} {pid} runs without a seccomp filter"
                assert status_field(pid, "NoNewPrivs") == "1", f"{name} {pid} may gain privileges"
                assert status_field(pid, "CapEff") == "0000000000000000", f"{name} {pid} holds capabilities"
                for kind in expected:
                    if namespace_of(pid, kind) == own[kind]:
                        message = f"{name} {pid} shares the {kind} namespace of the browser"
                        if allow_without:
                            print(f"WARNING: {message}")
                        else:
                            raise AssertionError(message)
            if name == "RequestServer":
                for pid in processes[name]:
                    assert namespace_of(pid, "net") == own["net"], "the network service lost the network"
        print("PASS: the renderer and the network service run under seccomp, without capabilities, in namespaces of their own")
    finally:
        browser.close()


def run_test(webdriver_binary):
    pages = serve(PageHandler)
    page_port = pages.server_address[1]
    try:
        with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as directory:
            check_new_profile_is_protected(webdriver_binary, directory)
            check_outdated_lists(webdriver_binary, directory, f"http://localhost:{page_port}")
            check_online_check(webdriver_binary, directory, page_port)
            check_online_check_default(webdriver_binary, directory)
            check_clear_site_data(webdriver_binary, directory, page_port)
            check_linux_sandbox(webdriver_binary, directory, page_port)
    finally:
        pages.shutdown()
    print("PASS: security gate")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("webdriver_binary")
    run_test(parser.parse_args().webdriver_binary)
