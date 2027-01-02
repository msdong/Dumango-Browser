#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# The fingerprinting protection adds faint noise to what a page reads back from a canvas: the same for every read of a
# site, different for another site, and gone when the user turns the protection off. Global Privacy Control is on.

import argparse
import http.server
import json
import os
import runpy
import subprocess
import tempfile
import threading

from pathlib import Path

helpers = runpy.run_path(str(Path(__file__).with_name("test-webdriver-delete-session.py")))

READ = """
    const canvas = document.createElement("canvas");
    canvas.width = 64;
    canvas.height = 64;
    const context = canvas.getContext("2d");
    context.fillStyle = "rgb(200, 100, 50)";
    context.fillRect(0, 0, 64, 64);
    const pixels = context.getImageData(0, 0, 64, 64).data;
    let changed = 0;
    for (let i = 0; i < pixels.length; i += 4) {
        if (pixels[i] !== 200 || pixels[i + 1] !== 100 || pixels[i + 2] !== 50 || pixels[i + 3] !== 255)
            changed++;
    }
    return {
        changed,
        url: canvas.toDataURL(),
        again: canvas.toDataURL(),
        cores: navigator.hardwareConcurrency,
        gpc: navigator.globalPrivacyControl,
    };
"""


# The sum that audio fingerprinting computes from an offline rendering.
AUDIO = """
    const done = arguments[arguments.length - 1];
    const context = new OfflineAudioContext(1, 5000, 44100);
    const oscillator = context.createOscillator();
    oscillator.type = "triangle";
    oscillator.frequency.value = 10000;
    const compressor = context.createDynamicsCompressor();
    oscillator.connect(compressor);
    compressor.connect(context.destination);
    oscillator.start(0);
    context.startRendering().then(buffer => {
        let sum = 0;
        for (const sample of buffer.getChannelData(0).slice(4000))
            sum += Math.abs(sample);
        done(sum);
    }, error => done("error " + error));
"""


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        body = b"<!DOCTYPE html><title>Fingerprint</title>"
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


def read(webdriver_binary, origins, settings):
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as directory:
        config = Path(directory) / "config"
        config.mkdir()
        (config / "Settings.json").write_text(json.dumps({"firstRunComplete": True, **settings}))
        process, port = helpers["launch_webdriver"](webdriver_binary, "--headless", "--profile-path", directory)
        session = None
        try:
            status, payload, raw = helpers["request"](port, "POST", "/session", {"capabilities": {"alwaysMatch": {"ladybird:headless": True}}})
            assert status == 200, raw
            session = payload["value"]["sessionId"]

            def call(method, path, body=None):
                status, payload, raw = helpers["request"](port, method, f"/session/{session}/{path}", body)
                assert status == 200, raw
                return payload["value"]

            results = []
            for origin in origins:
                call("POST", "url", {"url": f"{origin}/"})
                helpers["wait_for_compositor"](port, session)
                result = call("POST", "execute/sync", {"script": READ, "args": []})
                result["audio"] = call("POST", "execute/async", {"script": AUDIO, "args": []})
                results.append(result)
            return results
        finally:
            if session is not None:
                helpers["request"](port, "DELETE", f"/session/{session}")
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()


def run_test(webdriver_binary):
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    port = server.server_address[1]
    one, other = f"http://localhost:{port}", f"http://127.0.0.1:{port}"

    first, second, first_again = read(webdriver_binary, [one, other, one], {})
    assert 0 < first["changed"] < 64 * 64 // 8, first["changed"]
    assert first["url"] == first["again"] == first_again["url"], "the noise changes between reads of one site"
    assert first["url"] != second["url"], "two sites get the same noise"
    assert first["cores"] in (1, 2, 4, 8) and first["cores"] <= (os.cpu_count() or 1), first["cores"]
    assert first["gpc"] is True, first["gpc"]
    assert isinstance(first["audio"], float) and first["audio"] > 0, first["audio"]
    assert first["audio"] == first_again["audio"], "the audio noise changes between reads of one site"
    assert first["audio"] != second["audio"], "two sites get the same audio noise"

    (plain,) = read(webdriver_binary, [one], {"fingerprintingProtection": False})
    assert plain["changed"] == 0, plain["changed"]
    assert plain["url"] != first["url"]
    assert plain["audio"] != first["audio"] and abs(plain["audio"] - first["audio"]) < plain["audio"] * 1e-3, (plain["audio"], first["audio"])

    server.shutdown()
    print("PASS: canvas and audio readbacks carry the noise of their site, and Global Privacy Control is on")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("webdriver_binary")
    run_test(parser.parse_args().webdriver_binary)
