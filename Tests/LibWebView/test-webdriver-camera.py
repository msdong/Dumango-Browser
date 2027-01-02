#!/usr/bin/env python3
#
# Copyright (c) 2026-present, the Dumango Browser developers.
#
# SPDX-License-Identifier: BSD-2-Clause

# A page that may use the camera gets a video track whose frames a video element shows, sees the camera by an id of its
# own, and loses the track with the permission. Without the permission it gets nothing, and a screen is shared only
# after a user gesture. A camera plugged in later is announced with devicechange, comes first once it is the preferred
# camera, and can be opened by its id.

import argparse
import http.server
import json
import os
import runpy
import tempfile
import threading
import time

from pathlib import Path

helpers = runpy.run_path(str(Path(__file__).with_name("test-webdriver-delete-session.py")))

PAGE = b"""<!DOCTYPE html><title>Kamera</title><video id="v" autoplay muted playsinline></video>"""

OPEN_CAMERA = """
const done = arguments[arguments.length - 1];
window.deviceChanges = 0;
navigator.mediaDevices.addEventListener("devicechange", () => ++window.deviceChanges);
navigator.mediaDevices.getUserMedia({ video: { width: 320, height: 240 } }).then(async stream => {
    const video = document.getElementById("v");
    video.srcObject = stream;
    window.cameraStream = stream;
    for (let i = 0; i < 100 && video.videoWidth === 0; ++i)
        await new Promise(resolve => setTimeout(resolve, 50));
    const track = stream.getVideoTracks()[0];
    const devices = await navigator.mediaDevices.enumerateDevices();
    done({
        kind: track.kind,
        label: track.label,
        readyState: track.readyState,
        settings: track.getSettings(),
        capabilities: track.getCapabilities(),
        videoWidth: video.videoWidth,
        videoHeight: video.videoHeight,
        cameras: devices.filter(device => device.kind === "videoinput").map(device => ({ id: device.deviceId, label: device.label })),
    });
}, error => done({ error: error.name }));
"""

ASK_CAMERA = """
const done = arguments[arguments.length - 1];
navigator.mediaDevices.getUserMedia({ video: true }).then(stream => {
    stream.getTracks().forEach(track => track.stop());
    done({ ok: true });
}, error => done({ error: error.name }));
"""

# Two connections in one page: the camera's frames go out as VP8 through one and come back decoded from the other.
LOOPBACK_CALL = """
const done = arguments[arguments.length - 1];
(async () => {
    const stream = await navigator.mediaDevices.getUserMedia({ video: true });
    const sender = new RTCPeerConnection();
    const receiver = new RTCPeerConnection();
    sender.onicecandidate = event => event.candidate && receiver.addIceCandidate(event.candidate);
    receiver.onicecandidate = event => event.candidate && sender.addIceCandidate(event.candidate);
    const remoteTrack = new Promise(resolve => receiver.ontrack = event => resolve(event.track));
    stream.getTracks().forEach(track => sender.addTrack(track, stream));
    const offer = await sender.createOffer();
    await sender.setLocalDescription(offer);
    await receiver.setRemoteDescription(offer);
    const answer = await receiver.createAnswer();
    await receiver.setLocalDescription(answer);
    await sender.setRemoteDescription(answer);
    const track = await remoteTrack;
    const video = document.createElement("video");
    video.muted = true;
    video.autoplay = true;
    document.body.append(video);
    video.srcObject = new MediaStream([track]);
    for (let i = 0; i < 300 && video.videoWidth === 0; ++i)
        await new Promise(resolve => setTimeout(resolve, 50));
    const result = { kind: track.kind, width: video.videoWidth, height: video.videoHeight, vp8: answer.sdp.includes("VP8") };
    sender.close();
    receiver.close();
    stream.getTracks().forEach(track => track.stop());
    done(result);
})().catch(error => done({ error: String(error) }));
"""

WAIT_FOR_SECOND_CAMERA = """
const [changesBefore, done] = arguments;
(async () => {
    let cameras = [];
    for (let i = 0; i < 100; ++i) {
        if (window.deviceChanges > changesBefore) {
            const devices = await navigator.mediaDevices.enumerateDevices();
            cameras = devices.filter(device => device.kind === "videoinput").map(device => ({ id: device.deviceId, label: device.label }));
            break;
        }
        await new Promise(resolve => setTimeout(resolve, 50));
    }
    done({ changes: window.deviceChanges, cameras });
})().catch(error => done({ error: String(error) }));
"""

OPEN_CAMERA_BY_ID = """
const [deviceId, done] = arguments;
navigator.mediaDevices.getUserMedia({ video: { deviceId: { exact: deviceId } } }).then(stream => {
    const track = stream.getVideoTracks()[0];
    const result = { label: track.label, deviceId: track.getSettings().deviceId };
    stream.getTracks().forEach(track => track.stop());
    done(result);
}, error => done({ error: error.name, constraint: error.constraint }));
"""

SHARE_SCREEN_WITHOUT_GESTURE = """
const done = arguments[arguments.length - 1];
navigator.mediaDevices.getDisplayMedia({ video: true }).then(() => done({ ok: true }), error => done({ error: error.name }));
"""


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(PAGE)))
        self.end_headers()
        self.wfile.write(PAGE)

    def log_message(self, *args):
        pass


def run_test(webdriver_binary):
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    origin = f"http://localhost:{server.server_address[1]}"

    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as directory:
        config = Path(directory) / "config"
        config.mkdir()
        (config / "Settings.json").write_text(json.dumps({
            "firstRunComplete": True,
            "configVariables": {"media.preferred_camera": "dumango-test-camera-2\nDumango-Testkamera 2"},
        }))
        environment = dict(os.environ, DUMANGO_FAKE_CAMERA="hotplug")
        process, port = helpers["launch_webdriver"](webdriver_binary, "--headless", "--profile-path", directory, env=environment)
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

            def run_async(source):
                return call("POST", "execute/async", {"script": source, "args": []})

            def set_camera_permission(state):
                call("POST", "permissions", {"descriptor": {"name": "camera"}, "state": state})

            call("POST", "url", {"url": f"{origin}/"})

            set_camera_permission("denied")
            result = run_async(ASK_CAMERA)
            assert result.get("error") == "NotAllowedError", result
            print("PASS: a page without the camera permission gets no camera")

            set_camera_permission("granted")
            result = run_async(OPEN_CAMERA)
            assert "error" not in result, result
            assert result["kind"] == "video" and result["readyState"] == "live", result
            assert result["videoWidth"] == 320 and result["videoHeight"] == 240, result
            assert result["settings"]["width"] == 320 and result["settings"]["height"] == 240, result
            assert len(result["cameras"]) == 1 and result["cameras"][0]["label"] == "Dumango-Testkamera", result
            camera_id = result["cameras"][0]["id"]
            assert len(camera_id) == 32 and "dumango-test-camera" not in camera_id, result
            assert result["settings"]["deviceId"] == camera_id, result
            capabilities = result["capabilities"]
            assert capabilities["width"] == {"min": 320, "max": 320} and capabilities["height"] == {"min": 240, "max": 240}, result
            assert capabilities["deviceId"] == camera_id and capabilities["resizeMode"] == ["none"], result
            print("PASS: the camera's frames show in a video element, and the site sees the camera by an id of its own")

            changes_before = call("POST", "execute/sync", {"script": "return window.deviceChanges;", "args": []})
            result = call("POST", "execute/async", {"script": WAIT_FOR_SECOND_CAMERA, "args": [changes_before]})
            assert "error" not in result, result
            assert result["changes"] > changes_before, result
            assert [camera["label"] for camera in result["cameras"]] == ["Dumango-Testkamera 2", "Dumango-Testkamera"], result
            assert result["cameras"][1]["id"] == camera_id, result
            print("PASS: a camera plugged in later fires devicechange, and the preferred camera comes first")

            second_camera_id = result["cameras"][0]["id"]
            result = call("POST", "execute/async", {"script": OPEN_CAMERA_BY_ID, "args": [second_camera_id]})
            assert result.get("label") == "Dumango-Testkamera 2" and result.get("deviceId") == second_camera_id, result
            print("PASS: a page opens the camera it picks by its id")

            result = call("POST", "execute/async", {"script": OPEN_CAMERA_BY_ID, "args": ["no-such-camera"]})
            assert result.get("error") == "OverconstrainedError" and result.get("constraint") == "deviceId", result
            print("PASS: a camera asked for by an unknown id fails with OverconstrainedError")

            result = run_async(LOOPBACK_CALL)
            assert "error" not in result, result
            assert result["kind"] == "video" and result["vp8"], result
            assert result["width"] == 320 and result["height"] == 240, result
            print("PASS: a call sends the camera as VP8, and the other end shows the decoded frames")

            set_camera_permission("prompt")
            ended = False
            for _ in range(100):
                ended = call("POST", "execute/sync", {"script": "return window.cameraStream.getVideoTracks()[0].readyState;", "args": []}) == "ended"
                if ended:
                    break
                time.sleep(0.1)
            assert ended, "the camera track outlived its permission"
            print("PASS: the camera track ends with the permission")

            result = run_async(SHARE_SCREEN_WITHOUT_GESTURE)
            assert result.get("error") == "InvalidStateError", result
            print("PASS: a screen is not shared without a user gesture")
        finally:
            if session is not None:
                helpers["request"](port, "DELETE", f"/session/{session}")
            process.terminate()
            process.wait()
            server.shutdown()


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("webdriver_binary")
    arguments = parser.parse_args()
    run_test(arguments.webdriver_binary)
