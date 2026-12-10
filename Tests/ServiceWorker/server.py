#!/usr/bin/env python3
# Local test server for service worker checks. Two origins: 127.0.0.1:P1 and 127.0.0.1:P2.
import base64, http.server, sys, threading, time
from urllib.parse import urlparse, parse_qs

P1, P2 = int(sys.argv[1]), int(sys.argv[2])
PNG = base64.b64decode("iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8z8DwHwAFBQIAX8jx0gAAAABJRU5ErkJggg==")
counter = {"n": 0}
state = {"offline": False}
log = []

MEGA_SW = open(__file__.rsplit("/", 1)[0] + "/mega_sw.js").read().replace("__P2__", str(P2))
HARNESS = b"<!doctype html><meta charset=utf-8><title>t</title><body><script>window.ready=1</script></body>"


class H(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *a):
        pass

    def send(self, status, body=b"", ctype="text/plain", headers=None):
        if isinstance(body, str):
            body = body.encode()
        self.send_response(status)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        for k, v in (headers or {}).items():
            self.send_header(k, v)
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(body)

    def do_POST(self):
        n = int(self.headers.get("Content-Length") or 0)
        data = self.rfile.read(n) if n else b""
        self.send(200, b"posted:" + str(len(data)).encode())

    def do_GET(self):
        u = urlparse(self.path)
        q = parse_qs(u.query)
        p = u.path
        port = self.server.server_address[1]
        log.append((port, p, u.query, self.headers.get("Service-Worker"), self.headers.get("Service-Worker-Navigation-Preload")))
        acao = {"Access-Control-Allow-Origin": "*"}
        if p == "/log":
            return self.send(200, repr(log[-200:]))
        if p == "/plain.txt":
            return self.send(200, "secret-cross-origin-data", "text/plain")
        if p == "/cors.txt":
            return self.send(200, "cors-data", "text/plain", acao)
        if p == "/img.png":
            return self.send(200, PNG, "image/png")
        if p == "/err.js":
            return self.send(200, "throw new Error('secret-message-from-other-origin')", "text/javascript")
        if p == "/r302":
            return self.send(302, "", headers={"Location": q["to"][0]})
        if p == "/big":
            mb = int(q.get("mb", ["10"])[0])
            return self.send(200, b"x" * (mb * 1024 * 1024), "application/octet-stream")
        if p == "/vary-star":
            return self.send(200, "v", headers={"Vary": "*"})
        if p == "/partial":
            return self.send(206, "p", headers={"Content-Range": "bytes 0-0/10"})
        if p == "/cookie":
            return self.send(200, self.headers.get("Cookie") or "")
        if p == "/slow":
            time.sleep(float(q.get("s", ["2"])[0]))
            return self.send(200, "slow")
        # Registration edge cases
        if p == "/plain/sw.js":
            return self.send(200, MEGA_SW, "text/plain")
        if p == "/allowed/sw.js":
            return self.send(200, MEGA_SW, "text/javascript", {"Service-Worker-Allowed": "/"})
        if p == "/redir/sw.js":
            return self.send(302, "", headers={"Location": "/redir/real-sw.js"})
        if p == "/syntax/sw.js":
            return self.send(200, "this is (( not js", "text/javascript")
        if p == "/throwtop/sw.js":
            return self.send(200, "throw new Error('top')", "text/javascript")
        if p == "/loop/sw.js":
            return self.send(200, "while(true){}", "text/javascript")
        if p == "/installfail/sw.js":
            return self.send(200, "self.oninstall = e => e.waitUntil(Promise.reject(new Error('x')));", "text/javascript")
        if p == "/installhang/sw.js":
            return self.send(200, "self.oninstall = e => e.waitUntil(new Promise(()=>{}));", "text/javascript")
        if p == "/missing/sw.js":
            return self.send(404, "nope")
        if p == "/counter/sw.js":
            counter["n"] += 1
            return self.send(200, MEGA_SW + f"\n// v{counter['n']}\n", "text/javascript", {"Cache-Control": "max-age=86400"})
        if p == "/toggle":
            state["offline"] = q.get("off", ["0"])[0] == "1"
            return self.send(200, "offline=" + str(state["offline"]))
        if state["offline"] and p.endswith(".js"):
            return self.send(503, "offline")
        if p == "/infinite":
            # A response whose body never ends, until the browser goes away.
            self.send_response(200)
            self.send_header("Content-Type", "text/plain")
            self.send_header("Transfer-Encoding", "chunked")
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            try:
                for _ in range(600):
                    self.wfile.write(b"1\r\nx\r\n")
                    self.wfile.flush()
                    time.sleep(0.1)
            except OSError:
                pass
            return
        if p == "/sse":
            # Server-sent events: one event at once, then the connection stays open, as a live feed does.
            self.send_response(200)
            self.send_header("Content-Type", "text/event-stream")
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            try:
                self.wfile.write(b"data: one\n\n")
                self.wfile.flush()
                for _ in range(100):
                    time.sleep(0.1)
                    self.wfile.write(b": keepalive\n\n")
                    self.wfile.flush()
            except OSError:
                pass
            return
        if p == "/chunked":
            mb = int(q.get("mb", ["1"])[0])
            self.send_response(200)
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Transfer-Encoding", "chunked")
            self.end_headers()
            chunk = b"y" * (1024 * 1024)
            for _ in range(mb):
                self.wfile.write(b"%x\r\n" % len(chunk) + chunk + b"\r\n")
            self.wfile.write(b"0\r\n\r\n")
            return
        if p == "/noskip/sw.js":
            counter["n"] += 1
            src = MEGA_SW.replace("self.skipWaiting();", "").replace("e.waitUntil(self.clients.claim())", "0")
            return self.send(200, src + f"\n// v{counter['n']}\n", "text/javascript")
        if p.startswith("/coep/") and p.endswith(".html"):
            return self.send(200, HARNESS, "text/html", {"Cross-Origin-Embedder-Policy": "require-corp", "Cross-Origin-Opener-Policy": "same-origin"})
        if p.startswith("/tt/") and p.endswith(".html"):
            return self.send(200, HARNESS, "text/html", {"Content-Security-Policy": "require-trusted-types-for 'script'"})
        if p == "/setlib":
            state["lib"] = q.get("v", ["1"])[0]
            return self.send(200, "lib=" + state["lib"])
        if p == "/imp/lib.js":
            return self.send(200, f"self.LIBV = 'lib{state.get('lib', '1')}';", "text/javascript")
        if p == "/imp/sw.js":
            return self.send(200, "importScripts('lib.js');\nself.addEventListener('message', e => { if (e.data && e.data.cmd === 'libv') { e.stopImmediatePropagation(); e.ports[0].postMessage(self.LIBV); } });\n" + MEGA_SW, "text/javascript")
        if p == "/evalmsg/sw.js":
            return self.send(200, "self.clients.matchAll({includeUncontrolled: true}).then(cs => cs.forEach(c => c.postMessage('matched:' + cs.length)));", "text/javascript")
        if p == "/lateimp/sw.js":
            return self.send(200, "Promise.resolve().then(() => importScripts('/imp/lib.js'));\nself.addEventListener('message', e => { if (e.data && e.data.cmd === 'libv') { e.stopImmediatePropagation(); e.ports[0].postMessage(self.LIBV); } });\n" + MEGA_SW, "text/javascript")
        if p == "/slowimp/lib.js":
            time.sleep(1.5)
            return self.send(200, "self.LIBV = 'slow';", "text/javascript")
        if p == "/slowimp/sw.js":
            return self.send(200, "importScripts('lib.js');\n" + MEGA_SW, "text/javascript")
        if p == "/modimp/lib.js":
            time.sleep(1.5)
            return self.send(200, "export const LIBV = 'mod';", "text/javascript")
        if p == "/modimp/sw.js":
            return self.send(200, "import { LIBV } from './lib.js';\n" + MEGA_SW, "text/javascript")
        if p == "/import/sw.js":
            return self.send(200, f"importScripts('http://127.0.0.1:{P2}/err.js');", "text/javascript")
        if p.endswith("sw.js"):
            return self.send(200, MEGA_SW, "text/javascript")
        if p.endswith(".html"):
            return self.send(200, HARNESS, "text/html")
        if p.endswith(".png"):
            return self.send(200, PNG, "image/png")
        return self.send(200, "net:" + p + ("?" + u.query if u.query else ""), "text/plain")


class S(http.server.ThreadingHTTPServer):
    daemon_threads = True
    request_queue_size = 512


for port in (P1, P2):
    s = S(("127.0.0.1", port), H)
    threading.Thread(target=s.serve_forever, daemon=True).start()
print("ready", flush=True)
threading.Event().wait()
