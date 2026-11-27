#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Ladybird developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# Drives Meta/ladybird-mcp.py through a headless Ladybird: test-mcp-server.py <WebDriver>
# (or LADYBIRD_WEBDRIVER=<WebDriver> test-mcp-server.py)

import http.server
import json
import os
import subprocess
import sys
import threading
from pathlib import Path

PAGE = b"""<!doctype html><title>MCP test</title><body>
<h1>Hello</h1><label for=secret>Passwort</label><input id=secret type=password><input id=name><button id=go onclick="document.getElementById('out').textContent='hi ' + document.getElementById('name').value">Go</button>
<p id=out></p><script>document.cookie = 'seen=1; path=/'</script></body>"""


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200 if self.path == "/" else 404)
        self.send_header("Content-Type", "text/html")
        self.end_headers()
        self.wfile.write(PAGE if self.path == "/" else b"")

    def log_message(self, *args):
        pass


server = http.server.HTTPServer(("127.0.0.1", 0), Handler)
threading.Thread(target=server.serve_forever, daemon=True).start()
url = f"http://127.0.0.1:{server.server_port}/"

env = dict(os.environ, LADYBIRD_MCP_HEADLESS="1")
if len(sys.argv) > 1:
    env["LADYBIRD_WEBDRIVER"] = sys.argv[1]
process = subprocess.Popen(
    [sys.executable, str(Path(__file__).parents[2] / "Meta" / "ladybird-mcp.py")],
    stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, env=env,
)
next_id = 0


def call(method, params=None):
    global next_id
    next_id += 1
    process.stdin.write(json.dumps({"jsonrpc": "2.0", "id": next_id, "method": method, "params": params or {}}) + "\n")
    process.stdin.flush()
    return json.loads(process.stdout.readline())["result"]


def tool(name, **arguments):
    result = call("tools/call", {"name": name, "arguments": arguments})
    assert not result["isError"], (name, result)
    return result["content"][0].get("text") or result["content"][0]


try:
    assert "protocolVersion" in call("initialize", {"protocolVersion": "2024-11-05"})
    assert len(call("tools/list")["tools"]) >= 18
    assert "MCP test" in tool("navigate", url=url)
    assert "Hello" in tool("read_text")
    snapshot = tool("snapshot")
    assert '"selector": "#go"' in snapshot and '"selector": "#name"' in snapshot, snapshot
    tool("type", selector="#name", text="Ladybird")
    tool("type", selector="#secret", text="geheim123")
    # NB: What was typed into a field must never show up as its label.
    snapshot = tool("snapshot")
    assert "Ladybird" not in snapshot and "geheim123" not in snapshot and '"text": "Passwort"' in snapshot, snapshot
    tool("click", selector="#go")
    assert "hi Ladybird" in tool("read_text", selector="#out")
    assert tool("eval_js", script="return 1 + 2") .endswith("3")
    shot = call("tools/call", {"name": "screenshot", "arguments": {}})
    # NB: A machine without GPU buffers cannot take screenshots; the server must then say so rather than fail.
    assert (not shot["isError"] and shot["content"][0]["mimeType"] == "image/png") or "compositor" in shot["content"][0]["text"], shot
    listing = tool("cookies")
    assert listing.startswith("seen") and "value" not in listing, listing
    tool("cookies", action="delete_all")
    assert "No cookies" in tool("cookies")
    tool("tab_new", url=url)
    assert tool("tabs_list").count("MCP test") == 2
    tool("tab_close")
    assert call("tools/call", {"name": "navigate", "arguments": {"url": "javascript:alert(1)"}})["isError"]
    assert call("tools/call", {"name": "click", "arguments": {"selector": "#missing"}})["isError"]
    print("PASS")
finally:
    process.stdin.close()
    process.wait(timeout=30)
