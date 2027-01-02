#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Ladybird developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# A 2D canvas on the GPU that is read back again and again goes on drawing in memory. Its pixels, its transform and its
# clip must come along: every canvas here draws the same as a canvas that draws in memory from the start. Without a GPU,
# no canvas moves, and the test checks that readbacks keep the pixels right.

import argparse
import http.server
import importlib.util
import json
import subprocess
import tempfile
import threading
import time
from pathlib import Path

HELPERS_PATH = Path(__file__).with_name("test-webdriver-delete-session.py")
helpers_spec = importlib.util.spec_from_file_location("webdriver_helpers", HELPERS_PATH)
helpers = importlib.util.module_from_spec(helpers_spec)
helpers_spec.loader.exec_module(helpers)

PAGE = b"""<!DOCTYPE html><body><script>
function pair() {
    const canvases = [false, true].map(willReadFrequently => {
        const canvas = document.createElement("canvas");
        canvas.width = 64;
        canvas.height = 48;
        document.body.append(canvas);
        return canvas.getContext("2d", { willReadFrequently });
    });
    return canvases;
}
function readBack(context, times) {
    for (let i = 0; i < times; ++i)
        context.getImageData(0, 0, 64, 48);
}
function largestDifference(contexts) {
    const [a, b] = contexts.map(context => context.getImageData(0, 0, 64, 48).data);
    let largest = 0;
    for (let i = 0; i < a.length; ++i)
        largest = Math.max(largest, Math.abs(a[i] - b[i]));
    return largest;
}
function canDrawYet() {
    const context = document.createElement("canvas").getContext("2d");
    context.fillRect(0, 0, 4, 4);
    return context.getImageData(1, 1, 1, 1).data[3] === 255;
}
function pixel(context, x, y) {
    return Array.from(context.getImageData(x, y, 1, 1).data);
}
function transformComesAlong() {
    const contexts = pair();
    for (const context of contexts) {
        context.setTransform(1, 0, 0, 1, 10, 5);
        context.fillStyle = "rgb(255, 0, 0)";
        context.fillRect(0, 0, 20, 20);
        readBack(context, 5);
        context.fillStyle = "rgba(0, 0, 255, 0.5)";
        context.fillRect(15, 10, 20, 20);
        readBack(context, 2);
        context.putImageData(new ImageData(new Uint8ClampedArray(4 * 4 * 4).fill(200), 4, 4), 50, 40);
    }
    return { difference: largestDifference(contexts), blue: pixel(contexts[0], 40, 30), red: pixel(contexts[0], 12, 7), put: pixel(contexts[0], 51, 41) };
}
function clipStaysUntilRestored() {
    const contexts = pair();
    for (const context of contexts) {
        context.save();
        context.beginPath();
        context.rect(0, 0, 24, 24);
        context.clip();
        readBack(context, 5);
        context.fillStyle = "rgb(0, 128, 0)";
        context.fillRect(0, 0, 64, 48);
        context.restore();
        readBack(context, 5);
        context.fillStyle = "rgb(255, 255, 0)";
        context.fillRect(40, 30, 10, 10);
    }
    return { difference: largestDifference(contexts), clipped: pixel(contexts[0], 30, 30), green: pixel(contexts[0], 5, 5), yellow: pixel(contexts[0], 45, 35) };
}
</script>"""


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(PAGE)))
        self.end_headers()
        self.wfile.write(PAGE)

    def log_message(self, *arguments):
        pass


def run_script(port, session_id, script):
    status, payload, response_body = helpers.request(
        port, "POST", f"/session/{session_id}/execute/sync", {"script": script, "args": []}
    )
    if status != 200:
        raise AssertionError(f"Execute Script failed with HTTP {status}: {response_body}")
    return payload["value"]


def run_test(webdriver_binary):
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as profile:
        (Path(profile) / "config").mkdir()
        (Path(profile) / "config" / "Settings.json").write_text(json.dumps({"firstRunComplete": True}))
        # NB: Not in test mode, which paints on the CPU, so a GPU canvas exists where the machine has a GPU.
        webdriver, port = helpers.launch_webdriver(webdriver_binary, "--headless", "--profile-path", profile)
        try:
            session_id = helpers.create_session(port)
            status, _, response_body = helpers.request(
                port, "POST", f"/session/{session_id}/url", {"url": f"http://127.0.0.1:{server.server_address[1]}/"}
            )
            if status != 200:
                raise AssertionError(f"Navigate failed with HTTP {status}: {response_body}")

            # FIXME: A canvas that draws before the page process is connected to the Compositor loses what it draws.
            deadline = time.monotonic() + 30
            while not run_script(port, session_id, "return canDrawYet()"):
                if time.monotonic() >= deadline:
                    raise AssertionError("No canvas could draw")
                time.sleep(0.1)

            result = run_script(port, session_id, "return transformComesAlong()")
            if result["difference"] > 2:
                raise AssertionError(f"The canvas read back often draws differently: {result}")
            if result["red"] != [255, 0, 0, 255] or result["put"] != [200, 200, 200, 200]:
                raise AssertionError(f"The canvas lost pixels it had: {result}")
            if abs(result["blue"][2] - 255) > 2 or abs(result["blue"][3] - 128) > 2:
                raise AssertionError(f"The canvas lost its transform: {result}")

            result = run_script(port, session_id, "return clipStaysUntilRestored()")
            if result["difference"] > 2:
                raise AssertionError(f"The clipped canvas read back often draws differently: {result}")
            if result["clipped"] != [0, 0, 0, 0] or result["green"] != [0, 128, 0, 255] or result["yellow"] != [255, 255, 0, 255]:
                raise AssertionError(f"The canvas lost its clip: {result}")

            helpers.request(port, "DELETE", f"/session/{session_id}")
        finally:
            server.shutdown()
            webdriver.terminate()
            try:
                webdriver.wait(timeout=5)
            except subprocess.TimeoutExpired:
                webdriver.kill()
                webdriver.wait()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("webdriver_binary")
    args = parser.parse_args()
    run_test(args.webdriver_binary)


if __name__ == "__main__":
    main()
