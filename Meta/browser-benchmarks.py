#!/usr/bin/env python3
# Runs the BrowserBench suites (Speedometer 3.1, JetStream 3, MotionMark 1.3.1) in Dumango Browser, Firefox and Brave on
# the same machine, each run with a fresh, empty profile, and reports median and spread per browser and suite.
#
#   Meta/browser-benchmarks.py --runs 5 --label 2026.48.185
#   Meta/browser-benchmarks.py --browsers dumango --suites jetstream --runs 3 --dumango-webdriver Build/bin/WebDriver
#
# Every browser runs in its own Xvfb display (unless --display is given), so the runs neither disturb nor are disturbed
# by the desktop. Profiles live in a temporary folder that is deleted after each run, and every browser process is ended
# when its run is over. Results are written as JSON lines to <output>/runs.jsonl and as a summary to
# <output>/summary-<label>.md, so that the results of each release can be compared with the ones before.
#
# Firefox is driven over WebDriver BiDi, Brave over the Chrome DevTools Protocol and Dumango over its own WebDriver, all
# on 127.0.0.1 only.

import argparse
import base64
import datetime
import http.client
import json
import os
import platform
import shutil
import signal
import socket
import statistics
import struct
import subprocess
import sys
import tempfile
import time
import urllib.parse
from pathlib import Path

SUITES = {
    "speedometer": {
        "name": "Speedometer 3.1",
        "url": "https://browserbench.org/Speedometer3.1/?startAutomatically=true",
        "start": None,
        "done": "location.hash === '#summary'",
        # The mean score of all iterations and the mean time of each suite in milliseconds.
        "result": """(() => {
            const r = benchmarkClient._computeResults(benchmarkClient._measuredValuesList, 'score');
            const parts = {};
            for (const m of Object.values(benchmarkClient.metrics))
                if (!m.name.startsWith('Iteration-') && !m.name.includes('/') && m.name !== 'Total' && m.name !== 'Geomean' && m.name !== 'Score')
                    parts[m.name] = m.mean;
            // The time each suite spends in its test steps (Sync) and until the page has rendered them (Async).
            const phases = {};
            for (const m of Object.values(benchmarkClient.metrics)) {
                const names = m.name.split('/');
                if (names.length === 3 && (names[2] === 'Sync' || names[2] === 'Async')) {
                    phases[names[0]] ??= {Sync: 0, Async: 0};
                    phases[names[0]][names[2]] += m.mean;
                }
            }
            return JSON.stringify({score: r.mean, parts, phases});
        })()""",
        "timeout": 1800,
    },
    "jetstream": {
        "name": "JetStream 3.0",
        "url": "https://browserbench.org/JetStream/?startAutomatically=true",
        "start": None,
        "done": "typeof JetStream !== 'undefined' && JetStream.isDone === true",
        "result": """(() => {
            // The simple results give each subtest's score, or "FAILED"; the total is their geometric mean, as
            // JetStream computes it.
            const r = JetStream.resultsObject("simple");
            const parts = {};
            const failed = [];
            for (const [name, value] of Object.entries(r)) {
                if (value && typeof value === 'object' && typeof value.Score === 'number')
                    parts[name] = value.Score;
                else
                    failed.push(name);
            }
            const scores = Object.values(parts);
            const total = scores.length && !failed.length ? Math.exp(scores.reduce((a, s) => a + Math.log(s), 0) / scores.length) : null;
            if (failed.length)
                return JSON.stringify({score: total, parts, failed});
            return JSON.stringify({score: total, parts});
        })()""",
        "timeout": 3600,
        # The names and scores of the subtests that finished so far.
        "progress": """(() => JetStream.benchmarks.filter(b => b.results && b.results.length)
            .map(b => b.name + '=' + (typeof b.score === 'number' ? b.score.toFixed(2) : '?')).join(', '))()""",
    },
    "motionmark": {
        "name": "MotionMark 1.3.1",
        "url": "https://browserbench.org/MotionMark1.3.1/",
        "start": "document.readyState === 'complete' && window.benchmarkController ? (benchmarkController.startBenchmark(), true) : false",
        "done": "document.querySelector('#results') && document.querySelector('#results').classList.contains('selected')",
        "result": """(() => {
            const r = benchmarkRunnerClient.results;
            const parts = {};
            const iteration = r._results.iterationsResults ? r._results.iterationsResults[0] : r._results.iterations[0];
            const suites = iteration.testsResults || iteration.suites || {};
            for (const suite of Object.values(suites))
                for (const [name, test] of Object.entries(suite))
                    if (test && typeof test === 'object' && 'score' in test)
                        parts[name] = test.score;
            return JSON.stringify({score: r.score, parts});
        })()""",
        "timeout": 1800,
    },
}

# One MotionMark test on its own, from the developer page, which starts it at once from the options in its URL.
SUITES["motionmark-test"] = dict(SUITES["motionmark"], name="MotionMark 1.3.1 test",
                                 url="https://browserbench.org/MotionMark1.3.1/developer.html", start=None, timeout=600)
# Any page that reports its result by setting a document title that starts with RESULT, given with --page-url.
SUITES["page"] = {"name": "Page", "url": "", "start": None, "timeout": 600,
                  "done": "document.title.startsWith('RESULT')",
                  "result": "JSON.stringify({score: 0, title: document.title})"}
MOTIONMARK_OPTIONS = {"test-interval": 30, "display": "minimal", "tiles": "big", "controller": "ramp",
                      "kalman-process-error": 1, "kalman-measurement-error": 4, "time-measurement": "performance",
                      "warmup-length": 2000, "warmup-frame-count": 30, "first-frame-minimum-length": 0,
                      "system-frame-rate": 60, "frame-rate": 60}

WIDTH, HEIGHT = 1920, 1080


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def wait_for_port(port, timeout=60):
    deadline = time.time() + timeout
    while time.time() < deadline:
        try:
            with socket.create_connection(("127.0.0.1", port), timeout=1):
                return
        except OSError:
            time.sleep(0.2)
    raise TimeoutError(f"Nothing listens on port {port}")


class WebSocket:
    """A minimal client for text frames, enough for BiDi and CDP."""

    def __init__(self, url):
        parsed = urllib.parse.urlparse(url)
        self.sock = socket.create_connection((parsed.hostname, parsed.port), timeout=120)
        key = base64.b64encode(os.urandom(16)).decode()
        path = parsed.path + (("?" + parsed.query) if parsed.query else "")
        request = (f"GET {path} HTTP/1.1\r\nHost: {parsed.hostname}:{parsed.port}\r\nUpgrade: websocket\r\n"
                   f"Connection: Upgrade\r\nSec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\n\r\n")
        self.sock.sendall(request.encode())
        response = b""
        while b"\r\n\r\n" not in response:
            chunk = self.sock.recv(4096)
            if not chunk:
                raise ConnectionError("The WebSocket handshake failed")
            response += chunk
        if b" 101 " not in response.split(b"\r\n")[0]:
            raise ConnectionError(response.split(b"\r\n")[0].decode(errors="replace"))
        self.buffer = response.split(b"\r\n\r\n", 1)[1]
        self.next_id = 1

    def _read_exact(self, n):
        while len(self.buffer) < n:
            chunk = self.sock.recv(65536)
            if not chunk:
                raise ConnectionError("The WebSocket closed")
            self.buffer += chunk
        data, self.buffer = self.buffer[:n], self.buffer[n:]
        return data

    def send(self, message):
        payload = json.dumps(message).encode()
        header = bytearray([0x81])
        length = len(payload)
        if length < 126:
            header.append(0x80 | length)
        elif length < 65536:
            header.append(0x80 | 126)
            header += struct.pack(">H", length)
        else:
            header.append(0x80 | 127)
            header += struct.pack(">Q", length)
        mask = os.urandom(4)
        header += mask
        self.sock.sendall(bytes(header) + bytes(b ^ mask[i % 4] for i, b in enumerate(payload)))

    def receive(self):
        message = b""
        while True:
            first, second = self._read_exact(2)
            length = second & 0x7F
            if length == 126:
                length = struct.unpack(">H", self._read_exact(2))[0]
            elif length == 127:
                length = struct.unpack(">Q", self._read_exact(8))[0]
            if second & 0x80:
                mask = self._read_exact(4)
                data = bytes(b ^ mask[i % 4] for i, b in enumerate(self._read_exact(length)))
            else:
                data = self._read_exact(length)
            opcode = first & 0x0F
            if opcode == 0x8:
                raise ConnectionError("The WebSocket closed")
            if opcode in (0x9, 0xA):
                continue
            message += data
            if first & 0x80:
                return json.loads(message)

    def command(self, method, params, session=None):
        command_id = self.next_id
        self.next_id += 1
        message = {"id": command_id, "method": method, "params": params}
        if session:
            message["sessionId"] = session
        self.send(message)
        while True:
            reply = self.receive()
            if reply.get("id") == command_id:
                if "error" in reply and reply["error"]:
                    raise RuntimeError(f"{method}: {reply['error']} {reply.get('message', '')}")
                return reply.get("result", {})


class Browser:
    def __init__(self, display, workdir):
        self.display = display
        self.workdir = workdir
        self.process = None

    def environment(self):
        env = dict(os.environ)
        env["DISPLAY"] = self.display
        env.pop("WAYLAND_DISPLAY", None)
        env["MOZ_ENABLE_WAYLAND"] = "0"
        env["QT_QPA_PLATFORM"] = "xcb"
        return env

    def stop(self):
        if self.process and self.process.poll() is None:
            try:
                os.killpg(self.process.pid, signal.SIGTERM)
                self.process.wait(timeout=15)
            except (ProcessLookupError, subprocess.TimeoutExpired):
                try:
                    os.killpg(self.process.pid, signal.SIGKILL)
                except ProcessLookupError:
                    pass
        self.process = None


class Firefox(Browser):
    name = "Firefox"

    def start(self):
        profile = Path(self.workdir) / "firefox"
        profile.mkdir()
        # A profile without first-run pages, updates, telemetry or background traffic.
        prefs = {
            "browser.shell.checkDefaultBrowser": False,
            "browser.startup.homepage_override.mstone": "ignore",
            "browser.aboutwelcome.enabled": False,
            "datareporting.policy.dataSubmissionEnabled": False,
            "toolkit.telemetry.reportingpolicy.firstRun": False,
            "app.update.auto": False,
            "app.update.enabled": False,
            "browser.tabs.warnOnClose": False,
            "remote.prefs.recommended": True,
        }
        (profile / "user.js").write_text("".join(f'user_pref("{k}", {json.dumps(v)});\n' for k, v in prefs.items()))
        port = free_port()
        self.process = subprocess.Popen(
            ["firefox", "--no-remote", "--profile", str(profile), f"--remote-debugging-port={port}",
             f"--width={WIDTH}", f"--height={HEIGHT}", "about:blank"],
            env=self.environment(), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
        wait_for_port(port)
        self.ws = WebSocket(f"ws://127.0.0.1:{port}/session")
        self.ws.command("session.new", {"capabilities": {}})
        tree = self.ws.command("browsingContext.getTree", {})
        self.context = tree["contexts"][0]["context"]
        self.ws.command("browsingContext.setViewport", {"context": self.context, "viewport": {"width": WIDTH, "height": HEIGHT - 120}})

    def version(self):
        return subprocess.run(["firefox", "--version"], capture_output=True, text=True).stdout.strip()

    def navigate(self, url):
        self.ws.command("browsingContext.navigate", {"context": self.context, "url": url, "wait": "complete"})

    def evaluate(self, expression):
        result = self.ws.command("script.evaluate", {"expression": expression, "target": {"context": self.context}, "awaitPromise": False})
        if result.get("type") == "exception":
            raise RuntimeError(result.get("exceptionDetails", {}).get("text", "exception"))
        value = result.get("result", {})
        return value.get("value")


class Brave(Browser):
    name = "Brave"

    def command_prefix(self):
        if shutil.which("brave-browser"):
            return ["brave-browser"]
        if shutil.which("brave"):
            return ["brave"]
        return ["flatpak", "run", "com.brave.Browser"]

    def start(self):
        # NB: The Flatpak of Brave sees /tmp, so the profile lives in a folder there.
        self.profile = tempfile.mkdtemp(prefix="brave-bench-", dir="/tmp")
        port = free_port()
        self.process = subprocess.Popen(
            self.command_prefix() + [f"--user-data-dir={self.profile}", f"--remote-debugging-port={port}",
                                     "--remote-debugging-address=127.0.0.1", "--no-first-run", "--no-default-browser-check",
                                     "--disable-background-networking", "--disable-component-update",
                                     f"--window-size={WIDTH},{HEIGHT}", "--ozone-platform=x11", "about:blank"],
            env=self.environment(), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
        wait_for_port(port)
        deadline = time.time() + 30
        target = None
        while time.time() < deadline and not target:
            connection = http.client.HTTPConnection("127.0.0.1", port, timeout=10)
            connection.request("GET", "/json/list")
            targets = json.loads(connection.getresponse().read())
            target = next((t for t in targets if t.get("type") == "page"), None)
            if not target:
                time.sleep(0.5)
        self.ws = WebSocket(target["webSocketDebuggerUrl"])
        self.ws.command("Page.enable", {})
        self.ws.command("Runtime.enable", {})

    def stop(self):
        super().stop()
        shutil.rmtree(getattr(self, "profile", ""), ignore_errors=True)

    def version(self):
        return subprocess.run(self.command_prefix() + ["--version"], capture_output=True, text=True).stdout.strip()

    def navigate(self, url):
        self.ws.command("Page.navigate", {"url": url})
        deadline = time.time() + 120
        while time.time() < deadline:
            time.sleep(0.5)
            try:
                if self.evaluate("document.readyState") == "complete" and self.evaluate("location.href").startswith(url.split("?")[0]):
                    return
            except RuntimeError:
                pass

    def evaluate(self, expression):
        result = self.ws.command("Runtime.evaluate", {"expression": expression, "returnByValue": True})
        if "exceptionDetails" in result:
            raise RuntimeError(result["exceptionDetails"].get("text", "exception"))
        return result.get("result", {}).get("value")


class Dumango(Browser):
    name = "Dumango"

    def __init__(self, display, workdir, webdriver, disable_sandbox=False, exit_wait=0):
        super().__init__(display, workdir)
        self.webdriver = webdriver
        self.disable_sandbox = disable_sandbox
        self.exit_wait = exit_wait

    def request(self, method, path, body=None):
        connection = http.client.HTTPConnection("127.0.0.1", self.port, timeout=600)
        connection.request(method, path, body=json.dumps(body).encode() if body is not None else None,
                           headers={"Content-Type": "application/json"})
        payload = json.loads(connection.getresponse().read() or b"{}")
        connection.close()
        value = payload.get("value")
        if isinstance(value, dict) and "error" in value:
            raise RuntimeError(f"{value['error']}: {value.get('message', '')}")
        return value

    def start(self):
        profile = Path(self.workdir) / "dumango"
        (profile / "config").mkdir(parents=True)
        (profile / "config" / "Settings.json").write_text(json.dumps({"firstRunComplete": True}))
        self.port = free_port()
        self.process = subprocess.Popen(
            [self.webdriver, "--profile-path", str(profile), "-l", "127.0.0.1", "-p", str(self.port)]
            + (["--disable-sandbox"] if self.disable_sandbox else []),
            env=self.environment(), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
        wait_for_port(self.port)
        value = self.request("POST", "/session", {"capabilities": {"alwaysMatch": {"ladybird:headless": False}}})
        self.session = value["sessionId"]
        self.request("POST", f"/session/{self.session}/window/rect", {"x": 0, "y": 0, "width": WIDTH, "height": HEIGHT})

    def stop(self):
        try:
            self.request("DELETE", f"/session/{self.session}")
        except Exception:
            pass
        # Instrumented builds (Meta/pgo-train.py) write their profile only when a process exits on its own, so give the
        # browser and its helper processes time to quit before the process group is ended.
        deadline = time.monotonic() + self.exit_wait
        while self.process and time.monotonic() < deadline and self.other_processes_in_group():
            time.sleep(0.5)
        super().stop()

    def other_processes_in_group(self):
        group = self.process.pid
        for entry in Path("/proc").iterdir():
            if not entry.name.isdigit() or int(entry.name) == group:
                continue
            try:
                fields = (entry / "stat").read_text().rsplit(")", 1)[1].split()
            except OSError:
                continue
            if int(fields[2]) == group and fields[0] != "Z":
                return True
        return False

    def version(self):
        browser = Path(self.webdriver).with_name("Ladybird")
        result = subprocess.run([str(browser), "--version"], capture_output=True, text=True, env=self.environment())
        return (result.stdout or result.stderr).strip().splitlines()[0] if (result.stdout or result.stderr) else "Dumango"

    def navigate(self, url):
        self.request("POST", f"/session/{self.session}/url", {"url": url})

    def evaluate(self, expression):
        return self.request("POST", f"/session/{self.session}/execute/sync", {"script": f"return ({expression});", "args": []})


def run_suite(browser, suite, query=""):
    browser.navigate(suite["url"] + query)
    if suite["start"]:
        deadline = time.time() + 120
        while not browser.evaluate(suite["start"]):
            if time.time() > deadline:
                raise TimeoutError("The benchmark did not start")
            time.sleep(1)
    started = time.time()
    while True:
        time.sleep(5)
        try:
            if browser.evaluate(suite["done"]):
                break
        except (RuntimeError, ConnectionError, TimeoutError):
            pass
        if browser.process.poll() is not None:
            raise RuntimeError("The browser ended during the benchmark")
        if time.time() - started > suite["timeout"]:
            # The subtests that finished show where a run that does not complete gets stuck.
            partial = ""
            if suite.get("progress"):
                try:
                    partial = f" (finished: {browser.evaluate(suite['progress'])})"
                except (RuntimeError, ConnectionError, TimeoutError):
                    pass
            raise TimeoutError(f"The benchmark did not finish in time{partial}")
    result = json.loads(browser.evaluate(suite["result"]))
    result["seconds"] = round(time.time() - started, 1)
    return result


class Display:
    def __init__(self, display):
        self.given = display
        self.process = None

    def __enter__(self):
        if self.given:
            return self.given
        number = 90 + os.getpid() % 100
        self.process = subprocess.Popen(["Xvfb", f":{number}", "-screen", "0", f"{WIDTH}x{HEIGHT}x24", "-nolisten", "tcp"],
                                        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
        time.sleep(1.5)
        return f":{number}"

    def __exit__(self, *args):
        if self.process:
            self.process.terminate()
            self.process.wait(timeout=10)


def spread(values):
    if len(values) < 2:
        return 0.0
    return statistics.stdev(values) / statistics.mean(values) * 100


def summarize(records, label):
    lines = [f"# Benchmarks {label}", "",
             f"Machine: {platform.machine()}, {os.cpu_count()} threads, {platform.system()} {platform.release()}", "",
             "| Suite | Browser | Runs | Median | Min | Max | Spread (CV) |", "|---|---|---|---|---|---|---|"]
    keys = sorted({(r["suite"], r["browser"]) for r in records if "score" in r})
    medians = {}
    for suite, browser in keys:
        scores = [r["score"] for r in records if r["suite"] == suite and r["browser"] == browser and "score" in r]
        median = statistics.median(scores)
        medians[(suite, browser)] = median
        lines.append(f"| {SUITES[suite]['name']} | {browser} | {len(scores)} | {median:.2f} | {min(scores):.2f} | {max(scores):.2f} | {spread(scores):.1f} % |")
    failures = [r for r in records if "error" in r]
    if failures:
        lines += ["", "Runs that failed:"]
        lines += [f"- {SUITES[r['suite']]['name']} in {r['browser']}, run {r['run']}: {r['error']}" for r in failures]
    lines += ["", "Dumango relative to the others (median of medians):"]
    for suite in SUITES:
        own = medians.get((suite, "Dumango"))
        if not own:
            continue
        for other in ("Firefox", "Brave"):
            if medians.get((suite, other)):
                lines.append(f"- {SUITES[suite]['name']}: {own / medians[(suite, other)] * 100:.0f} % of {other}")
    # The subtests where Dumango is furthest behind, which is where profiling should start.
    lines += ["", "Subtests furthest behind (Dumango median / best other median):"]
    for suite in SUITES:
        def part_medians(browser):
            parts = {}
            for r in records:
                if r["suite"] == suite and r["browser"] == browser and "parts" in r:
                    for name, value in r["parts"].items():
                        parts.setdefault(name, []).append(value)
            return {name: statistics.median(values) for name, values in parts.items()}
        own = part_medians("Dumango")
        others = [part_medians(b) for b in ("Firefox", "Brave")]
        if not own or not any(others):
            continue
        # Speedometer reports times (lower is better), the others scores (higher is better).
        lower_is_better = suite == "speedometer"
        ratios = []
        for name, value in own.items():
            candidates = [o[name] for o in others if name in o]
            if not candidates or not value:
                continue
            best = min(candidates) if lower_is_better else max(candidates)
            ratios.append((best / value if lower_is_better else value / best, name))
        ratios.sort()
        lines.append(f"- {SUITES[suite]['name']}: " + ", ".join(f"{name} {ratio * 100:.0f} %" for ratio, name in ratios[:8]))
    return "\n".join(lines) + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--browsers", default="dumango,firefox,brave")
    parser.add_argument("--page-url", help="for the suite page: the page to open")
    parser.add_argument("--motionmark-test", help="for the suite motionmark-test: the test, such as Images")
    parser.add_argument("--motionmark-complexity", type=int,
                        help="for the suite motionmark-test: run with this fixed complexity instead of ramping")
    parser.add_argument("--suites", default="speedometer,jetstream,motionmark")
    parser.add_argument("--runs", type=int, default=5)
    parser.add_argument("--label", default=datetime.date.today().isoformat())
    parser.add_argument("--output", default=str(Path.home() / ".local/share/dumango/benchmarks"))
    parser.add_argument("--dumango-webdriver", default="/opt/dumango-browser/bin/WebDriver")
    parser.add_argument("--display", help="Use this X display instead of an own Xvfb")
    parser.add_argument("--summary-only", action="store_true", help="Only write the summary of the runs recorded for --label")
    parser.add_argument("--jetstream-tests", help="Run only these JetStream subtests, separated by commas, to profile them")
    parser.add_argument("--speedometer-suites", help="Run only these Speedometer suites, separated by commas, to profile them")
    parser.add_argument("--speedometer-iterations", type=int, help="Iterations of each Speedometer run (default 10)")
    parser.add_argument("--dumango-disable-sandbox", action="store_true", help="Run Dumango's helper processes without sandbox (profile recording only)")
    parser.add_argument("--dumango-exit-wait", type=float, default=0, help="Seconds to wait for Dumango's processes to quit after each run")
    args = parser.parse_args()

    # A run that is stopped still quits its browsers and removes their profiles.
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(143))

    output = Path(args.output)
    output.mkdir(parents=True, exist_ok=True)
    runs_file = output / "runs.jsonl"

    if not args.summary_only:
        browsers = args.browsers.split(",")
        suites = args.suites.split(",")
        with Display(args.display) as display:
            for run in range(1, args.runs + 1):
                # Browsers take turns within each run, so a slow phase of the machine affects all of them alike.
                for browser_name in browsers:
                    for suite_name in suites:
                        workdir = tempfile.mkdtemp(prefix="bench-")
                        browser = {"dumango": lambda: Dumango(display, workdir, args.dumango_webdriver,
                                                                     args.dumango_disable_sandbox, args.dumango_exit_wait),
                                   "firefox": lambda: Firefox(display, workdir),
                                   "brave": lambda: Brave(display, workdir)}[browser_name]()
                        record = {"label": args.label, "time": datetime.datetime.now().isoformat(timespec="seconds"),
                                  "browser": browser.name, "suite": suite_name, "run": run}
                        try:
                            record["version"] = browser.version()
                            browser.start()
                            query = ""
                            if suite_name == "jetstream" and args.jetstream_tests:
                                query = f"&test={urllib.parse.quote(args.jetstream_tests)}"
                                record["subset"] = args.jetstream_tests
                            if suite_name == "speedometer" and args.speedometer_suites:
                                query += f"&suites={urllib.parse.quote(args.speedometer_suites)}"
                                record["subset"] = args.speedometer_suites
                            if suite_name == "speedometer" and args.speedometer_iterations:
                                query += f"&iterationCount={args.speedometer_iterations}"
                                record["iterations"] = args.speedometer_iterations
                            if suite_name == "page":
                                query = args.page_url
                                record["subset"] = args.page_url
                            if suite_name == "motionmark-test":
                                options = dict(MOTIONMARK_OPTIONS, **{"suite-name": "MotionMark",
                                                                      "test-name": args.motionmark_test})
                                if args.motionmark_complexity:
                                    options.update(controller="fixed", complexity=args.motionmark_complexity)
                                query = "?" + urllib.parse.urlencode(options)
                                record["subset"] = args.motionmark_test
                            record.update(run_suite(browser, SUITES[suite_name], query))
                            if not isinstance(record.get("score"), (int, float)):
                                record.pop("score", None)
                                raise RuntimeError("Subtests failed: " + ", ".join(record.get("failed", [])))
                            print(f"{browser.name} {SUITES[suite_name]['name']} run {run}: {record['score']:.2f}"
                                  + (f" {record['title']}" if "title" in record else ""), flush=True)
                        except Exception as error:
                            record["error"] = f"{type(error).__name__}: {error}"
                            print(f"{browser.name} {SUITES[suite_name]['name']} run {run} failed: {record['error']}", flush=True)
                        finally:
                            browser.stop()
                            shutil.rmtree(workdir, ignore_errors=True)
                        with runs_file.open("a") as f:
                            f.write(json.dumps(record) + "\n")

    records = [json.loads(line) for line in runs_file.read_text().splitlines() if line.strip()]
    records = [r for r in records if r.get("label") == args.label]
    summary = summarize(records, args.label)
    (output / f"summary-{args.label}.md").write_text(summary)
    print(summary)


if __name__ == "__main__":
    main()
