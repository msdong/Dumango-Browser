#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# The new tab page shows the logo a favorite's site names, fetched from the site, and the weather of the place the user
# picks, which a server standing in for Open-Meteo answers here.

import argparse
import base64
import http.server
import json
import os
import runpy
import subprocess
import tempfile
import threading
import time

from pathlib import Path

helpers = runpy.run_path(str(Path(__file__).with_name("test-webdriver-delete-session.py")))

# A 1x1 PNG.
PNG = base64.b64decode("iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg==")
HOME = b"""<!DOCTYPE html><html><head><title>Beispiel</title>
<link rel="icon" href="/small.ico">
<link rel="apple-touch-icon" sizes="180x180" href="/touch.png">
</head><body>Beispiel</body></html>"""
PLACES = {"results": [{"name": "Berlin", "latitude": 52.52, "longitude": 13.41, "country": "Deutschland", "admin1": "Berlin"}]}
FORECAST = {
    "current": {"temperature_2m": 7.4, "apparent_temperature": 4.9, "relative_humidity_2m": 80, "weather_code": 2, "is_day": 1, "wind_speed_10m": 14.2},
    "daily": {"temperature_2m_max": [9.1], "temperature_2m_min": [2.3]},
}


class Handler(http.server.BaseHTTPRequestHandler):
    def respond(self, body, content_type):
        self.send_response(200)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        if self.path.startswith("/touch.png"):
            self.respond(PNG, "image/png")
        elif self.path.startswith("/v1/search"):
            self.respond(json.dumps(PLACES).encode(), "application/json")
        elif self.path.startswith("/v1/forecast"):
            self.server.forecasts += 1
            self.respond(json.dumps(FORECAST).encode(), "application/json")
        elif self.path == "/":
            self.respond(HOME, "text/html")
        else:
            self.send_response(404)
            self.end_headers()

    def log_message(self, *args):
        pass


def run_test(webdriver_binary):
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    server.forecasts = 0
    threading.Thread(target=server.serve_forever, daemon=True).start()
    origin = f"http://localhost:{server.server_address[1]}"

    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as directory:
        config = Path(directory) / "config"
        config.mkdir()
        settings = {"firstRunComplete": True, "newTabFavorites": [{"url": f"{origin}/", "title": "Beispiel"}]}
        (config / "Settings.json").write_text(json.dumps(settings))
        environment = dict(os.environ, DUMANGO_OPEN_METEO_ENDPOINT=origin)
        process, port = helpers["launch_webdriver"](webdriver_binary, "--headless", "--profile-path", directory, env=environment)
        session = None
        try:
            status, payload, raw = helpers["request"](
                port, "POST", "/session", {"capabilities": {"alwaysMatch": {"ladybird:headless": True}}}
            )
            assert status == 200, raw
            session = payload["value"]["sessionId"]

            def call(method, path, body=None):
                status, payload, raw = helpers["request"](port, method, f"/session/{session}/{path}", body)
                assert status == 200, raw
                return payload["value"]

            def script(source, *args):
                return call("POST", "execute/sync", {"script": source, "args": list(args)})

            def wait_for(condition, what):
                for _ in range(100):
                    if condition():
                        return
                    time.sleep(0.1)
                raise AssertionError(f"timed out waiting for {what}")

            call("POST", "url", {"url": "about:newtab"})

            # The tile shows the touch icon the site names, not its small favicon.
            logo = "return document.querySelector('#favorites .square img')?.getAttribute('src') ?? '';"
            wait_for(lambda: script(logo).startswith("data:image/png;base64,"), "the logo of the favorite")
            assert script(logo) == "data:image/png;base64," + base64.b64encode(PNG).decode(), script(logo)

            # The engine menu of the search field offers the built-in engines, and the one chosen is used from then on.
            script("document.querySelector('#engine-button').click();")
            names = script("return [...document.querySelectorAll('#engine-menu button span:last-child')].map(name => name.textContent);")
            assert "DuckDuckGo" in names and "Google" in names, names
            script("[...document.querySelectorAll('#engine-menu button')].find(button => button.lastElementChild.textContent === 'DuckDuckGo').click();")
            assert script("return document.querySelector('#search').placeholder;") == "Mit DuckDuckGo suchen"

            # Nothing is asked of the weather service before the user chose a place.
            assert server.forecasts == 0
            script("document.querySelector('#weather-change').click();")
            script("const s = document.querySelector('#weather-search'); s.value = 'Berl'; s.dispatchEvent(new Event('input'));")
            wait_for(lambda: script("return !!document.querySelector('#weather-places button');"), "the places")
            script("document.querySelector('#weather-places button').click();")
            wait_for(lambda: script("return document.querySelector('#weather-temperature').textContent;") == "7 °C", "the weather")
            assert script("return document.querySelector('#weather-description').textContent;") == "Teilweise bewölkt"
            assert script("return document.querySelector('#weather-place').textContent;") == "Berlin"

            # The refresh button asks again.
            script("document.querySelector('#weather-refresh').click();")
            wait_for(lambda: server.forecasts >= 2, "the refreshed weather")

            # The engine and the place are kept by the browser, so the next new tab has them again.
            call("POST", "url", {"url": "about:newtab"})
            wait_for(lambda: script("return document.querySelector('#search').placeholder;") == "Mit DuckDuckGo suchen", "the kept engine")
            wait_for(lambda: script("return document.querySelector('#weather-place').textContent;") == "Berlin", "the kept place")
            wait_for(lambda: script("return document.querySelector('#weather-temperature').textContent;") == "7 °C", "the weather of the kept place")

            if os.environ.get("DUMANGO_SCREENSHOT_DIRECTORY"):
                screenshot = call("GET", "screenshot")
                Path(os.environ["DUMANGO_SCREENSHOT_DIRECTORY"], "new-tab.png").write_bytes(base64.b64decode(screenshot))

            print("PASS: the new tab page shows the sites' logos and the weather")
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
