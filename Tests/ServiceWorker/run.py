#!/usr/bin/env python3
# Service worker regression tests: the browser runs headless through WebDriver with a scratch profile, against a local
# server on two origins. Run before every release:
#
#     python3 Tests/ServiceWorker/run.py --webdriver Build/release/bin/WebDriver
#
# A suite or a group alone: run.py --webdriver ... audit:quota basics:fetch
# The exit status is 1 when a test fails that is expected to pass, when a page or the browser stops responding, or when
# a crash report appears.
import argparse, http.client, importlib, json, os, shutil, subprocess, sys, tempfile, time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
P1, P2, WDPORT = 18431, 18432, 18499
O1, O2 = f"http://127.0.0.1:{P1}", f"http://127.0.0.1:{P2}"

# Suite, group, and the settings the profile starts with. Registrations reach other processes only in other tab
# processes, which tabs of one site get once every tab has its own process.
SUITES = [
    ("basics", "all", {}),
    ("audit", "all", {}),
    ("audit", "m8", {"tabProcesses": "perTab"}),
]

# Tests that fail for something not implemented yet. They are reported but don't fail the run; one that passes is noted,
# so that it can leave this list.
KNOWN_FAILURES = {
    "fetch.stream_open_first_chunk",  # Streamed responses of a worker (audit M4).
    "sw.message_source",  # ExtendableMessageEvent.source in the worker.
}

WD = None
PROFILE = None
LOG = None
results = []


def req(method, path, body=None, timeout=90):
    c = http.client.HTTPConnection("127.0.0.1", WDPORT, timeout=timeout)
    c.request(method, path, body=json.dumps(body) if body is not None else None, headers={"Content-Type": "application/json"})
    r = c.getresponse()
    data = r.read()
    c.close()
    try:
        v = json.loads(data).get("value")
    except Exception:
        v = data.decode(errors="replace")
    if r.status != 200:
        raise RuntimeError(f"{r.status} {v}")
    return v


class Browser:
    settings = {}

    def __init__(self, fresh):
        if fresh and PROFILE.exists():
            shutil.rmtree(PROFILE)
        (PROFILE / "config").mkdir(parents=True, exist_ok=True)
        (PROFILE / "config" / "Settings.json").write_text(json.dumps({"firstRunComplete": True, **Browser.settings}))
        self.wd = subprocess.Popen([WD, "--headless", "--port", str(WDPORT), "--profile-path", str(PROFILE)], stdout=open(LOG, "a"), stderr=subprocess.STDOUT)
        for _ in range(100):
            try:
                req("GET", "/status")
                break
            except Exception:
                time.sleep(0.1)
        self.sid = req("POST", "/session", {"capabilities": {}})["sessionId"]
        self.call("POST", "timeouts", {"script": 60000, "pageLoad": 30000})

    def call(self, m, p, b=None, timeout=90):
        return req(m, f"/session/{self.sid}/{p}", b, timeout)

    def go(self, url):
        return self.call("POST", "url", {"url": url})

    def js(self, src, timeout=90):
        # NB: A test that waits longer than the usual script timeout gets its own.
        script_timeout = max(60000, (timeout - 10) * 1000)
        if script_timeout != getattr(self, "script_timeout", 60000):
            self.call("POST", "timeouts", {"script": script_timeout})
            self.script_timeout = script_timeout
        script = "const done = arguments[arguments.length - 1]; (async () => {" + src + "})().then(r => done(r), e => done('JSERR ' + e));"
        return self.call("POST", "execute/async", {"script": script, "args": []}, timeout)

    def alive(self):
        try:
            self.call("GET", "url", timeout=10)
            return True
        except Exception:
            return False

    def quit(self):
        try:
            req("DELETE", f"/session/{self.sid}", timeout=20)
        except Exception:
            pass
        self.wd.terminate()
        try:
            self.wd.wait(10)
        except Exception:
            self.wd.kill()


def crashes():
    out = []
    for d in PROFILE.rglob("CrashReports"):
        out += [str(f) for f in d.iterdir() if not f.name.endswith(".pending")]
    return sorted(out)


# Helpers every test's script can use.
H = r"""
const sleep = ms => new Promise(r => setTimeout(r, ms));
const withTimeout = (p, ms) => Promise.race([p, sleep(ms).then(() => 'TIMEOUT')]);
async function reg(url, opts) { const r = await navigator.serviceWorker.register(url, opts); await waitActive(r); return r; }
async function waitActive(r) { const w = r.installing || r.waiting || r.active; if (w && w.state !== 'activated') await new Promise(res => { w.addEventListener('statechange', () => { if (w.state === 'activated' || w.state === 'redundant') res(); }); setTimeout(res, 8000); }); }
async function ctrl() { if (navigator.serviceWorker.controller) return true; await withTimeout(new Promise(r => navigator.serviceWorker.addEventListener('controllerchange', r)), 5000); return !!navigator.serviceWorker.controller; }
async function f(url, opts) { try { const r = await withTimeout(fetch(url, opts), 8000); if (r === 'TIMEOUT') return 'TIMEOUT'; const t = await withTimeout(r.text(), 8000); return r.type + '|' + r.status + '|' + (typeof t === 'string' ? t.slice(0, 80) : t); } catch (e) { return 'ERR ' + e.name; } }
function msg(w, data) { return withTimeout(new Promise(r => { const c = new MessageChannel(); c.port1.onmessage = e => r(e.data); w.postMessage(data, [c.port2]); }), 8000); }
function frame(src) { return new Promise(r => { const i = document.createElement('iframe'); i.src = src; i.onload = () => r(i); i.onerror = () => r(i); document.body.appendChild(i); setTimeout(() => r(i), 8000); }); }
"""


def T(b, name, url, src, expect=None, timeout=90):
    t0 = time.time()
    before = crashes()
    try:
        if url:
            b.go(url)
        r = b.js(H + src, timeout)
    except Exception as e:
        r = "EXC " + str(e)[:300]
    dt = time.time() - t0
    alive = b.alive()
    new_crash = [c for c in crashes() if c not in before]
    ok = None
    if expect is not None:
        ok = expect(r) if callable(expect) else (r == expect)
    results.append({"name": name, "result": r, "ok": ok, "secs": round(dt, 2), "alive": alive, "crash": new_crash})
    flag = {True: "OK  ", False: "FAIL", None: "INFO"}[ok]
    if ok is False and name in KNOWN_FAILURES:
        flag = "KNOWN"
    print(f"{flag:5s} {name:40s} {dt:6.2f}s alive={alive} crash={len(new_crash)} -> {json.dumps(r)[:300]}", flush=True)
    return r


def main():
    global WD, PROFILE, LOG
    parser = argparse.ArgumentParser(description="Service worker regression tests")
    parser.add_argument("--webdriver", default=os.environ.get("WD"), help="path to the WebDriver binary of the build to test")
    parser.add_argument("--work-dir", help="where the scratch profile goes (default: beside the build, as the tests store up to about 1.2 GB)")
    parser.add_argument("selection", nargs="*", help="suite or suite:group, such as audit:quota")
    args = parser.parse_args()
    if not args.webdriver or not Path(args.webdriver).is_file():
        parser.error("--webdriver must name the WebDriver binary of the build")
    WD = str(Path(args.webdriver).resolve())
    work = Path(args.work_dir) if args.work_dir else Path(WD).parent.parent
    work.mkdir(parents=True, exist_ok=True)
    tmp = Path(tempfile.mkdtemp(prefix="sw-regression-", dir=work))
    PROFILE, LOG = tmp / "profile", tmp / "webdriver.log"

    suites = SUITES
    if args.selection:
        suites = []
        for selected in args.selection:
            name, _, group = selected.partition(":")
            for suite in SUITES:
                if suite[0] != name:
                    continue
                if not group:
                    suites.append(suite)
                elif (group == "m8") == (suite[1] == "m8"):
                    suites.append((name, group, suite[2]))

    srv = subprocess.Popen([sys.executable, str(HERE / "server.py"), str(P1), str(P2)], stdout=subprocess.PIPE)
    srv.stdout.readline()
    keep = False
    try:
        for name, group, settings in suites:
            print(f"== {name}:{group}", flush=True)
            Browser.settings = settings
            b = Browser(fresh=True)
            try:
                importlib.import_module(f"suite_{name}").run(b, T, O1, O2, group, Browser)
            finally:
                try:
                    b.quit()
                except Exception:
                    pass
    finally:
        srv.terminate()
        failed = [r for r in results if (r["ok"] is False and r["name"] not in KNOWN_FAILURES) or not r["alive"] or r["crash"]]
        fixed = [r["name"] for r in results if r["ok"] is True and r["name"] in KNOWN_FAILURES]
        (tmp / "results.json").write_text(json.dumps(results, indent=1))
        print(f"\n{len(results)} tests, {len(failed)} failed, {sum(1 for r in results if r['ok'] is False and r['name'] in KNOWN_FAILURES)} known failures")
        for r in failed:
            print(f"FAILED {r['name']}: {json.dumps(r['result'])[:200]} alive={r['alive']} crash={r['crash']}")
        for n in fixed:
            print(f"NOW PASSES (remove from KNOWN_FAILURES): {n}")
        if failed:
            keep = True
            print(f"Profile, log and results kept in {tmp}")
        else:
            shutil.rmtree(tmp, ignore_errors=True)
    sys.exit(1 if keep else 0)


if __name__ == "__main__":
    main()
