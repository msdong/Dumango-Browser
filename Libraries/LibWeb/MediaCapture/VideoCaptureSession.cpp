/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibWeb/MediaCapture/MediaStreamTrack.h>
#include <LibWeb/MediaCapture/VideoCaptureSession.h>
#include <LibWeb/Page/Page.h>

namespace Web::MediaCapture {

NonnullRefPtr<VideoCaptureSession> VideoCaptureSession::create(Page& page, VideoCaptureSourceKind source_kind)
{
    return adopt_ref(*new VideoCaptureSession(&page, source_kind));
}

NonnullRefPtr<VideoCaptureSession> VideoCaptureSession::create_remote()
{
    return adopt_ref(*new VideoCaptureSession(nullptr, VideoCaptureSourceKind::Remote));
}

VideoCaptureSession::VideoCaptureSession(Page* page, VideoCaptureSourceKind source_kind)
    : m_page(page)
    , m_source_kind(source_kind)
{
}

VideoCaptureSession::~VideoCaptureSession() = default;

void VideoCaptureSession::start(HTML::CrossProcessId document_id, ByteString const& device_id, u32 ideal_width, u32 ideal_height, u32 ideal_frame_rate, Function<void(ErrorOr<VideoCaptureStartedInfo>)> on_started)
{
    m_on_started = move(on_started);
    auto page = m_page.ptr();
    if (!page) {
        did_start(Error::from_string_literal("The page is gone"));
        return;
    }
    m_capture_id = page->start_video_capture(document_id, m_source_kind, device_id, ideal_width, ideal_height, ideal_frame_rate, *this);
}

void VideoCaptureSession::add_track(MediaStreamTrack& track)
{
    m_tracks.append(track);
}

void VideoCaptureSession::remove_track(MediaStreamTrack& track)
{
    m_tracks.remove_all_matching([&](auto const& existing) { return !existing.ptr() || existing.ptr().ptr() == &track; });
    // The camera turns off with the last track that films with it.
    if (m_tracks.is_empty())
        stop();
}

void VideoCaptureSession::stop()
{
    if (m_ended)
        return;
    m_ended = true;
    m_latest_frame.clear();
    if (auto page = m_page.ptr(); page && m_capture_id != 0)
        page->stop_video_capture(m_capture_id);
}

void VideoCaptureSession::did_start(ErrorOr<VideoCaptureStartedInfo> result)
{
    if (!result.is_error())
        m_started_info = result.value();
    else
        m_ended = true;
    if (auto on_started = move(m_on_started))
        on_started(move(result));
}

void VideoCaptureSession::did_receive_frame(Gfx::DecodedImageFrame frame)
{
    if (m_ended)
        return;
    m_latest_frame = move(frame);
    // A track may stop while it is told of the frame, which changes the list.
    auto tracks = m_tracks;
    for (auto const& weak_track : tracks) {
        if (auto track = weak_track.ptr())
            track->video_frame_arrived({});
    }
}

void VideoCaptureSession::did_end()
{
    if (m_ended)
        return;
    m_ended = true;
    m_latest_frame.clear();
    if (auto on_started = move(m_on_started)) {
        on_started(Error::from_string_literal("The capture ended before it started"));
        return;
    }
    auto tracks = m_tracks;
    for (auto const& weak_track : tracks) {
        if (auto track = weak_track.ptr())
            track->video_source_ended({});
    }
}

}
