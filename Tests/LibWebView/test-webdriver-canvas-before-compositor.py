#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Ladybird developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# A profile that has never started has no cached facts of the system, so the browser starts its Compositor only once
# the system probe reports, a moment after the first page loads. What a 2D canvas draws in that moment, when the page
# loads and in its first animation frame, must show once the Compositor is up, and be read back the same. A page that
# reads its canvas back before the Compositor is up waits for it, and sees what it drew, not a transparent canvas.

import argparse
import base64
import http.server
import importlib.util
import io
import json
import struct
import subprocess
import tempfile
import threading
import time
import zlib
from pathlib import Path

HELPERS_PATH = Path(__file__).with_name("test-webdriver-delete-session.py")
helpers_spec = importlib.util.spec_from_file_location("webdriver_helpers", HELPERS_PATH)
helpers = importlib.util.module_from_spec(helpers_spec)
helpers_spec.loader.exec_module(helpers)

PAGE = b"""<!DOCTYPE html><body style="margin: 0; background: white"><canvas id="c" width="200" height="200"></canvas>
<script>
    const context = c.getContext("2d");
    context.fillStyle = "rgb(255, 0, 0)";
    context.fillRect(0, 0, 200, 100);
    window.earlyRead = [...context.getImageData(5, 5, 1, 1).data];
    const blank = document.createElement("canvas");
    blank.width = blank.height = 200;
    window.earlyDataURLIsBlank = c.toDataURL() === blank.toDataURL();
    context.font = "40px sans-serif";
    context.fillStyle = "rgb(0, 0, 255)";
    context.fillText("Hallo", 10, 160);
    requestAnimationFrame(() => {
        context.fillStyle = "rgb(0, 255, 0)";
        context.fillRect(150, 150, 50, 50);
    });
</script>"""


class PageHandler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(PAGE)))
        self.end_headers()
        self.wfile.write(PAGE)

    def log_message(self, *arguments):
        pass


def png_pixel(png, x, y):
    # A minimal reader for the 8-bit RGB(A) PNGs that WebDriver returns.
    assert png[:8] == b"\x89PNG\r\n\x1a\n"
    position = 8
    width = height = color_type = None
    data = b""
    while position < len(png):
        length, kind = struct.unpack(">I4s", png[position : position + 8])
        chunk = png[position + 8 : position + 8 + length]
        if kind == b"IHDR":
            width, height, bit_depth, color_type = struct.unpack(">IIBB", chunk[:10])
            assert bit_depth == 8 and color_type in (2, 6)
        elif kind == b"IDAT":
            data += chunk
        position += 12 + length
    channels = 4 if color_type == 6 else 3
    stride = width * channels
    raw = zlib.decompress(data)
    rows = []
    previous = bytearray(stride)
    for row in range(y + 1):
        offset = row * (stride + 1)
        filter_type = raw[offset]
        line = bytearray(raw[offset + 1 : offset + 1 + stride])
        for i in range(stride):
            left = line[i - channels] if i >= channels else 0
            up = previous[i]
            up_left = previous[i - channels] if i >= channels else 0
            if filter_type == 1:
                line[i] = (line[i] + left) & 0xFF
            elif filter_type == 2:
                line[i] = (line[i] + up) & 0xFF
            elif filter_type == 3:
                line[i] = (line[i] + (left + up) // 2) & 0xFF
            elif filter_type == 4:
                estimate = left + up - up_left
                distances = (abs(estimate - left), abs(estimate - up), abs(estimate - up_left))
                predictor = (left, up, up_left)[distances.index(min(distances))]
                line[i] = (line[i] + predictor) & 0xFF
        previous = line
        rows.append(line)
    return tuple(rows[y][x * channels : x * channels + 3])


def run_test(webdriver_binary):
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), PageHandler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as profile:
        (Path(profile) / "config").mkdir()
        (Path(profile) / "config" / "Settings.json").write_text(json.dumps({"firstRunComplete": True}))
        webdriver, webdriver_port = helpers.launch_webdriver(webdriver_binary, "--headless", "--profile-path", profile)
        try:
            session_id = helpers.create_session(webdriver_port)
            status, _, body = helpers.request(
                webdriver_port, "POST", f"/session/{session_id}/url", {"url": f"http://127.0.0.1:{server.server_address[1]}/"}
            )
            assert status == 200, body

            expected = {(5, 5): (255, 0, 0), (175, 175): (0, 255, 0)}
            deadline = time.monotonic() + 20
            while True:
                status, payload, body = helpers.request(webdriver_port, "GET", f"/session/{session_id}/screenshot")
                if status == 200:
                    png = base64.b64decode(payload["value"])
                    pixels = {point: png_pixel(png, *point) for point in expected}
                    if pixels == expected:
                        break
                if time.monotonic() >= deadline:
                    raise AssertionError(f"The canvas did not show what it drew before the Compositor was up: {body if status != 200 else pixels}")
                time.sleep(0.2)

            status, payload, body = helpers.request(
                webdriver_port,
                "POST",
                f"/session/{session_id}/execute/sync",
                {"script": "const d = c.getContext('2d'); return [[...d.getImageData(5, 5, 1, 1).data], [...d.getImageData(175, 175, 1, 1).data]];", "args": []},
            )
            assert status == 200, body
            assert payload["value"] == [[255, 0, 0, 255], [0, 255, 0, 255]], payload

            status, payload, body = helpers.request(
                webdriver_port,
                "POST",
                f"/session/{session_id}/execute/sync",
                {"script": "return [window.earlyRead, window.earlyDataURLIsBlank];", "args": []},
            )
            assert status == 200, body
            early_read, early_data_url_is_blank = payload["value"]
            assert early_read == [255, 0, 0, 255], f"The canvas read back before the Compositor was up: {early_read}"
            assert early_data_url_is_blank is False, "toDataURL() before the Compositor was up gave an empty canvas"
        finally:
            webdriver.terminate()
            try:
                webdriver.wait(timeout=5)
            except subprocess.TimeoutExpired:
                webdriver.kill()
                webdriver.wait()
            server.shutdown()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("webdriver_binary")
    arguments = parser.parse_args()
    run_test(arguments.webdriver_binary)


if __name__ == "__main__":
    main()
