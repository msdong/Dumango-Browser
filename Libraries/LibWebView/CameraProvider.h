/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteString.h>
#include <AK/Function.h>
#include <AK/HashMap.h>
#include <AK/Optional.h>
#include <AK/Vector.h>
#include <AK/kmalloc.h>
#include <AK/RefPtr.h>
#include <LibCore/AnonymousBuffer.h>
#include <LibCore/Forward.h>
#include <LibWebView/Export.h>

namespace WebView {

// What the browser may film or share: a camera, or (for screen sharing) a screen or window the user picks.
enum class VideoCaptureSource : u8 {
    Camera,
    Screen,
};

struct CameraDevice {
    ByteString id;
    ByteString label;
};

struct VideoCaptureSettings {
    VideoCaptureSource source { VideoCaptureSource::Camera };
    ByteString device_id;
    // The site that asks, for the browser's own question before a screen is shared.
    ByteString site;
    u32 ideal_width { 640 };
    u32 ideal_height { 480 };
    u32 ideal_frame_rate { 30 };
};

struct VideoCaptureStarted {
    ByteString device_id;
    ByteString label;
    u32 width { 0 };
    u32 height { 0 };
};

// One frame, as BGRx pixels with the given row pitch, in shared memory of its own that nobody writes to again.
struct VideoCaptureFrame {
    Core::AnonymousBuffer pixels;
    u32 width { 0 };
    u32 height { 0 };
    u32 pitch { 0 };
};

// Opens cameras and screens for the pages that hold the permission. The browser process asks for every capture; the
// renderer never touches a device. Captures are numbered by the provider, and each ends once, with on_ended, whether
// the page stopped it or the device went away.
class WEBVIEW_API CameraProvider {
public:
    AK_ALLOC_WITH_KMALLOC;

    using CaptureId = u64;

    struct Callbacks {
        Function<void(ErrorOr<VideoCaptureStarted>)> on_started;
        Function<void(VideoCaptureFrame)> on_frame;
        Function<void()> on_ended;
    };

    virtual ~CameraProvider() = default;

    virtual bool is_available() const = 0;
    virtual void list_devices(Function<void(Vector<CameraDevice>)> on_complete) = 0;
    virtual CaptureId start_capture(VideoCaptureSettings, Callbacks) = 0;
    virtual void stop_capture(CaptureId) = 0;

    // Called when a camera was plugged in or out, once the cameras were listed at least once.
    Function<void()> on_devices_changed;
};

// The camera the user prefers, from the settings: its system id and its name. Sites get it first, as the default camera.
struct PreferredCamera {
    ByteString id;
    ByteString label;
};

WEBVIEW_API Optional<PreferredCamera> preferred_camera_from_settings();
// The camera that best fits the preferred one: the same id and name, else the same name (Linux numbers its cameras in the
// order they were plugged in), else the same id.
WEBVIEW_API Optional<size_t> index_of_preferred_camera(PreferredCamera const&, Vector<CameraDevice> const&);
WEBVIEW_API void put_preferred_camera_first(Vector<CameraDevice>&);

// The provider of a browser built without video capture: there is no camera, and nothing can be filmed.
class WEBVIEW_API NoCameraProvider final : public CameraProvider {
public:
    virtual bool is_available() const override { return false; }
    virtual void list_devices(Function<void(Vector<CameraDevice>)> on_complete) override { on_complete({}); }
    virtual CaptureId start_capture(VideoCaptureSettings, Callbacks callbacks) override
    {
        auto id = m_next_id++;
        if (callbacks.on_started)
            callbacks.on_started(Error::from_string_literal("Video capture is not supported"));
        return id;
    }
    virtual void stop_capture(CaptureId) override { }

private:
    CaptureId m_next_id { 1 };
};

}

namespace WebView {

// A camera for automated tests on machines without one: it draws a moving pattern. The browser uses it only while the
// environment variable DUMANGO_FAKE_CAMERA is set, and never instead of the cameras a UI provides.
class WEBVIEW_API FakeCameraProvider final : public CameraProvider {
public:
    static bool is_requested();

    FakeCameraProvider();
    virtual ~FakeCameraProvider() override;

    virtual bool is_available() const override { return true; }
    virtual void list_devices(Function<void(Vector<CameraDevice>)> on_complete) override;
    virtual CaptureId start_capture(VideoCaptureSettings, Callbacks) override;
    virtual void stop_capture(CaptureId) override;

private:
    struct Capture;
    HashMap<CaptureId, NonnullOwnPtr<Capture>> m_captures;
    CaptureId m_next_id { 1 };
    RefPtr<Core::Timer> m_hotplug_timer;
    bool m_second_camera_plugged { false };
};

}
