/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibCore/Environment.h>
#include <LibCore/EventLoop.h>
#include <LibCore/Timer.h>
#include <LibWebView/CameraProvider.h>

namespace WebView {

static constexpr auto FAKE_CAMERA_ID = "dumango-test-camera"sv;
static constexpr u32 FAKE_FRAME_WIDTH = 320;
static constexpr u32 FAKE_FRAME_HEIGHT = 240;

struct FakeCameraProvider::Capture {
    AK_ALLOC_WITH_KMALLOC;

    Callbacks callbacks;
    RefPtr<Core::Timer> timer;
    u32 frame_number { 0 };
};

bool FakeCameraProvider::is_requested()
{
    return Core::Environment::has("DUMANGO_FAKE_CAMERA"sv);
}

FakeCameraProvider::FakeCameraProvider() = default;
FakeCameraProvider::~FakeCameraProvider() = default;

void FakeCameraProvider::list_devices(Function<void(Vector<CameraDevice>)> on_complete)
{
    on_complete({ CameraDevice { FAKE_CAMERA_ID, "Dumango-Testkamera"sv } });
}

CameraProvider::CaptureId FakeCameraProvider::start_capture(VideoCaptureSettings settings, Callbacks callbacks)
{
    auto id = m_next_id++;
    auto capture = make<Capture>();
    capture->callbacks = move(callbacks);
    auto interval = static_cast<int>(1000 / clamp(settings.ideal_frame_rate, 1u, 30u));
    auto is_screen = settings.source == VideoCaptureSource::Screen;
    capture->timer = Core::Timer::create_repeating(AK::Duration::from_milliseconds(interval), [this, id, is_screen] {
        auto it = m_captures.find(id);
        if (it == m_captures.end())
            return;
        auto& capture = *it->value;
        auto buffer = Core::AnonymousBuffer::create_with_size(FAKE_FRAME_WIDTH * FAKE_FRAME_HEIGHT * 4);
        if (buffer.is_error())
            return;
        auto* pixels = buffer.value().data<u8>();
        auto phase = capture.frame_number++ * 4 % FAKE_FRAME_WIDTH;
        for (u32 y = 0; y < FAKE_FRAME_HEIGHT; ++y) {
            for (u32 x = 0; x < FAKE_FRAME_WIDTH; ++x) {
                auto* pixel = pixels + (y * FAKE_FRAME_WIDTH + x) * 4;
                auto in_box = x >= phase && x < phase + 32 && y >= 80 && y < 160;
                pixel[0] = in_box ? 255 : static_cast<u8>(is_screen ? 200 : x * 255 / FAKE_FRAME_WIDTH);
                pixel[1] = in_box ? 255 : static_cast<u8>(y * 255 / FAKE_FRAME_HEIGHT);
                pixel[2] = in_box ? 255 : static_cast<u8>(is_screen ? 40 : 128);
                pixel[3] = 255;
            }
        }
        if (capture.callbacks.on_frame)
            capture.callbacks.on_frame({ buffer.release_value(), FAKE_FRAME_WIDTH, FAKE_FRAME_HEIGHT, FAKE_FRAME_WIDTH * 4 });
    });
    capture->timer->start();
    m_captures.set(id, move(capture));

    // NB: The capture starts once its caller knows its id, like a real device does.
    Core::deferred_invoke([this, id, is_screen] {
        auto it = m_captures.find(id);
        if (it == m_captures.end() || !it->value->callbacks.on_started)
            return;
        it->value->callbacks.on_started(VideoCaptureStarted {
            .device_id = is_screen ? ByteString {} : ByteString { FAKE_CAMERA_ID },
            .label = is_screen ? "Bildschirm"sv : "Dumango-Testkamera"sv,
            .width = FAKE_FRAME_WIDTH,
            .height = FAKE_FRAME_HEIGHT,
        });
    });
    return id;
}

void FakeCameraProvider::stop_capture(CaptureId id)
{
    m_captures.remove(id);
}

}
