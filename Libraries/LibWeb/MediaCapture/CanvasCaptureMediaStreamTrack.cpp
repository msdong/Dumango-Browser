/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibGC/Heap.h>
#include <LibWeb/HTML/HTMLCanvasElement.h>
#include <LibWeb/MediaCapture/CanvasCaptureMediaStreamTrack.h>
#include <LibWeb/Platform/Timer.h>

namespace Web::MediaCapture {

GC_DEFINE_ALLOCATOR(CanvasCaptureSource);
GC_DEFINE_ALLOCATOR(CanvasCaptureMediaStreamTrack);

// Without a frame request rate, a canvas is filmed whenever it changes, at most this often.
static constexpr double maximum_frames_per_second = 60;

GC::Ref<CanvasCaptureSource> CanvasCaptureSource::create(HTML::HTMLCanvasElement& canvas, Optional<double> frame_request_rate)
{
    auto source = GC::Heap::the().allocate<CanvasCaptureSource>(canvas, frame_request_rate);
    // The stream starts with what the canvas shows now, so that its consumers know the size of its frames.
    source->m_capture_pending = true;
    source->schedule_capture();
    return source;
}

CanvasCaptureSource::CanvasCaptureSource(HTML::HTMLCanvasElement& canvas, Optional<double> frame_request_rate)
    : m_canvas(canvas)
    , m_session(VideoCaptureSession::create_remote())
    , m_frame_request_rate(frame_request_rate)
{
}

void CanvasCaptureSource::visit_edges(Cell::Visitor& visitor)
{
    Base::visit_edges(visitor);
    visitor.visit(m_canvas);
    visitor.visit(m_timer);
}

// https://w3c.github.io/mediacapture-fromelement/#dom-htmlcanvaselement-capturestream
void CanvasCaptureSource::canvas_content_changed()
{
    if (has_ended())
        return;

    // A frameRequestRate of 0 captures a frame only after requestFrame().
    if (m_frame_request_rate == 0.0 && !m_frame_capture_requested)
        return;

    m_capture_pending = true;
    schedule_capture();
}

// https://w3c.github.io/mediacapture-fromelement/#dom-canvascapturemediastreamtrack-requestframe
void CanvasCaptureSource::request_frame()
{
    if (has_ended())
        return;

    // Set the [[frameCaptureRequested]] internal slot of track to true. The next frame of the canvas is captured, even
    // one that shows what the canvas already shows.
    m_frame_capture_requested = true;
    m_capture_pending = true;
    schedule_capture();
}

void CanvasCaptureSource::schedule_capture()
{
    if (m_timer && m_timer->is_active())
        return;

    double frames_per_second = maximum_frames_per_second;
    if (m_frame_request_rate.has_value() && *m_frame_request_rate > 0)
        frames_per_second = *m_frame_request_rate;
    auto interval = AK::Duration::from_microseconds(static_cast<i64>(1'000'000.0 / frames_per_second));

    auto delay = AK::Duration::zero();
    if (m_last_capture.has_value()) {
        auto next_capture = *m_last_capture + interval;
        auto now = MonotonicTime::now();
        if (next_capture > now)
            delay = next_capture - now;
    }

    if (!m_timer)
        m_timer = Platform::Timer::create_single_shot(heap(), delay, GC::create_function(heap(), GC::captures(*this), [](CanvasCaptureSource& self) { self.capture_frame(); }));
    else
        m_timer->set_interval(delay);
    m_timer->start();
}

void CanvasCaptureSource::capture_frame()
{
    if (has_ended() || !m_capture_pending)
        return;
    m_capture_pending = false;
    m_frame_capture_requested = false;
    m_last_capture = MonotonicTime::now();

    // A canvas whose bitmap is not origin-clean gives no more frames: what it shows must not reach the page.
    if (!m_canvas->is_origin_clean())
        return;

    if (auto frame = m_canvas->get_srgb_frame_from_surface(); frame.has_value())
        m_session->did_receive_frame(frame.release_value());
}

GC::Ref<CanvasCaptureMediaStreamTrack> CanvasCaptureMediaStreamTrack::create(CanvasCaptureSource& source)
{
    auto track = GC::Heap::the().allocate<CanvasCaptureMediaStreamTrack>(source);
    initialize_new_track(*track, MediaStreamTrackKind::Video, {}, false);
    track->set_video_capture_session(source.session());

    // The settings tell consumers, such as a MediaRecorder started right away, the size of the frames to come.
    MediaTrackSettings settings;
    settings.width = source.canvas().width();
    settings.height = source.canvas().height();
    if (auto rate = source.frame_request_rate(); rate.has_value())
        settings.frame_rate = *rate;
    track->set_settings(move(settings));
    return track;
}

CanvasCaptureMediaStreamTrack::CanvasCaptureMediaStreamTrack(CanvasCaptureSource& source)
    : m_source(source)
{
}

CanvasCaptureMediaStreamTrack::~CanvasCaptureMediaStreamTrack() = default;

GC::Ref<MediaStreamTrack> CanvasCaptureMediaStreamTrack::allocate_clone() const
{
    return GC::Heap::the().allocate<CanvasCaptureMediaStreamTrack>(m_source);
}

void CanvasCaptureMediaStreamTrack::visit_edges(Cell::Visitor& visitor)
{
    Base::visit_edges(visitor);
    visitor.visit(m_source);
}

// https://w3c.github.io/mediacapture-fromelement/#dom-canvascapturemediastreamtrack-canvas
GC::Ref<HTML::HTMLCanvasElement> CanvasCaptureMediaStreamTrack::canvas() const
{
    return m_source->canvas();
}

// https://w3c.github.io/mediacapture-fromelement/#dom-canvascapturemediastreamtrack-requestframe
void CanvasCaptureMediaStreamTrack::request_frame()
{
    m_source->request_frame();
}

}
