/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibCore/Environment.h>
#include <LibCore/EventLoop.h>
#include <LibCore/Timer.h>
#include <LibWebView/Application.h>
#include <LibWebView/CameraProvider.h>
#include <LibWebView/Settings.h>

namespace WebView {

Optional<PreferredCamera> preferred_camera_from_settings()
{
    auto const& value = Application::settings().config_variable(ConfigVariableID::PreferredCamera);
    if (!value.is_string() || value.as_string().is_empty())
        return {};
    auto string = value.as_string().to_byte_string();
    auto separator = string.find('\n');
    if (!separator.has_value())
        return {};
    return PreferredCamera { string.substring(0, *separator), string.substring(*separator + 1) };
}

Optional<size_t> index_of_preferred_camera(PreferredCamera const& preferred, Vector<CameraDevice> const& devices)
{
    for (size_t i = 0; i < devices.size(); ++i) {
        if (devices[i].id == preferred.id && devices[i].label == preferred.label)
            return i;
    }
    if (!preferred.label.is_empty()) {
        for (size_t i = 0; i < devices.size(); ++i) {
            if (devices[i].label == preferred.label)
                return i;
        }
    }
    for (size_t i = 0; i < devices.size(); ++i) {
        if (devices[i].id == preferred.id)
            return i;
    }
    return {};
}

void put_preferred_camera_first(Vector<CameraDevice>& devices)
{
    auto preferred = preferred_camera_from_settings();
    if (!preferred.has_value())
        return;
    auto index = index_of_preferred_camera(*preferred, devices);
    if (!index.has_value() || *index == 0)
        return;
    auto device = devices.take(*index);
    devices.prepend(move(device));
}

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

static constexpr auto FAKE_SECOND_CAMERA_ID = "dumango-test-camera-2"sv;

// With DUMANGO_FAKE_CAMERA=hotplug, a second test camera is plugged in shortly after the cameras were first listed, which
// lets tests see a camera come.
void FakeCameraProvider::list_devices(Function<void(Vector<CameraDevice>)> on_complete)
{
    Vector<CameraDevice> devices { CameraDevice { FAKE_CAMERA_ID, "Dumango-Testkamera"sv } };
    if (m_second_camera_plugged)
        devices.append(CameraDevice { FAKE_SECOND_CAMERA_ID, "Dumango-Testkamera 2"sv });
    if (!m_hotplug_timer && Core::Environment::get("DUMANGO_FAKE_CAMERA"sv) == "hotplug"sv) {
        m_hotplug_timer = Core::Timer::create_single_shot(AK::Duration::from_milliseconds(1500), [this] {
            m_second_camera_plugged = true;
            if (on_devices_changed)
                on_devices_changed();
        });
        m_hotplug_timer->start();
    }
    on_complete(move(devices));
}

CameraProvider::CaptureId FakeCameraProvider::start_capture(VideoCaptureSettings settings, Callbacks callbacks)
{
    auto id = m_next_id++;
    auto capture = make<Capture>();
    capture->callbacks = move(callbacks);
    auto interval = static_cast<int>(1000 / clamp(settings.ideal_frame_rate, 1u, 30u));
    auto is_screen = settings.source == VideoCaptureSource::Screen;
    auto is_second_camera = !is_screen && m_second_camera_plugged && settings.device_id == FAKE_SECOND_CAMERA_ID;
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
    Core::deferred_invoke([this, id, is_screen, is_second_camera] {
        auto it = m_captures.find(id);
        if (it == m_captures.end() || !it->value->callbacks.on_started)
            return;
        it->value->callbacks.on_started(VideoCaptureStarted {
            .device_id = is_screen ? ByteString {} : ByteString { is_second_camera ? FAKE_SECOND_CAMERA_ID : FAKE_CAMERA_ID },
            .label = is_screen ? "Bildschirm"sv : (is_second_camera ? "Dumango-Testkamera 2"sv : "Dumango-Testkamera"sv),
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
