/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteString.h>
#include <AK/Function.h>
#include <AK/RefCounted.h>
#include <AK/Vector.h>
#include <AK/kmalloc.h>
#include <LibGC/Weak.h>
#include <LibGfx/DecodedImageFrame.h>
#include <LibWeb/Export.h>
#include <LibWeb/Forward.h>
#include <LibWebCommon/HTML/CrossProcessId.h>

namespace Web::MediaCapture {

// What a page films: a camera, or a screen or window the user picked. The values match the browser's own.
enum class VideoCaptureSourceKind : u8 {
    Camera,
    Screen,
    // The video a WebRTC peer sends, which the page decodes itself.
    Remote,
};

struct VideoCaptureStartedInfo {
    ByteString device_id;
    ByteString label;
    u32 width { 0 };
    u32 height { 0 };
};

// One capture the browser runs for a page, which every track of the device shares, clones included. The capture lasts
// while a live track holds it, and ends for all of them at once when the device or the permission goes away.
class WEB_API VideoCaptureSession final : public RefCounted<VideoCaptureSession> {
public:
    AK_ALLOC_WITH_KMALLOC;

    static NonnullRefPtr<VideoCaptureSession> create(Page&, VideoCaptureSourceKind);
    // A session that no device feeds: its frames come from whoever made it, such as a WebRTC receiver.
    static NonnullRefPtr<VideoCaptureSession> create_remote();
    ~VideoCaptureSession();

    VideoCaptureSourceKind source_kind() const { return m_source_kind; }
    u64 capture_id() const { return m_capture_id; }
    bool has_ended() const { return m_ended; }

    // Asks the browser for the capture. on_started runs once, with the device that was opened or with the failure.
    void start(HTML::CrossProcessId document_id, ByteString const& device_id, u32 ideal_width, u32 ideal_height, u32 ideal_frame_rate, Function<void(ErrorOr<VideoCaptureStartedInfo>)> on_started);

    Optional<Gfx::DecodedImageFrame> const& latest_frame() const { return m_latest_frame; }
    Optional<VideoCaptureStartedInfo> const& started_info() const { return m_started_info; }

    void add_track(MediaStreamTrack&);
    void remove_track(MediaStreamTrack&);

    // From the browser, through the page.
    void did_start(ErrorOr<VideoCaptureStartedInfo>);
    void did_receive_frame(Gfx::DecodedImageFrame);
    void did_end();

private:
    VideoCaptureSession(Page*, VideoCaptureSourceKind);

    void stop();

    GC::Weak<Page> m_page;
    VideoCaptureSourceKind m_source_kind { VideoCaptureSourceKind::Camera };
    u64 m_capture_id { 0 };
    bool m_ended { false };
    Function<void(ErrorOr<VideoCaptureStartedInfo>)> m_on_started;
    Optional<VideoCaptureStartedInfo> m_started_info;
    Optional<Gfx::DecodedImageFrame> m_latest_frame;
    Vector<GC::Weak<MediaStreamTrack>> m_tracks;
};

}
