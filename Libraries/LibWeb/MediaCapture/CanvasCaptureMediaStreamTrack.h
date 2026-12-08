/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Time.h>
#include <LibGC/Cell.h>
#include <LibWeb/Bindings/CanvasCaptureMediaStreamTrack.h>
#include <LibWeb/Forward.h>
#include <LibWeb/MediaCapture/MediaStreamTrack.h>
#include <LibWeb/MediaCapture/VideoCaptureSession.h>

namespace Web::MediaCapture {

// What a canvas films for its capture tracks: one per captureStream() call, shared by the clones of its track.
// https://w3c.github.io/mediacapture-fromelement/#dom-htmlcanvaselement-capturestream
class CanvasCaptureSource final : public GC::Cell {
    GC_CELL(CanvasCaptureSource, GC::Cell);
    GC_DECLARE_ALLOCATOR(CanvasCaptureSource);

public:
    static GC::Ref<CanvasCaptureSource> create(HTML::HTMLCanvasElement&, Optional<double> frame_request_rate);

    HTML::HTMLCanvasElement& canvas() const { return m_canvas; }
    NonnullRefPtr<VideoCaptureSession> const& session() const { return m_session; }
    bool has_ended() const { return m_session->has_ended(); }
    Optional<double> frame_request_rate() const { return m_frame_request_rate; }

    void canvas_content_changed();
    void request_frame();

private:
    CanvasCaptureSource(HTML::HTMLCanvasElement&, Optional<double> frame_request_rate);

    virtual void visit_edges(Cell::Visitor&) override;

    void schedule_capture();
    void capture_frame();

    GC::Ref<HTML::HTMLCanvasElement> m_canvas;
    NonnullRefPtr<VideoCaptureSession> m_session;
    Optional<double> m_frame_request_rate;
    bool m_frame_capture_requested { false };
    bool m_capture_pending { false };
    Optional<MonotonicTime> m_last_capture;
    GC::Ptr<Platform::Timer> m_timer;
};

// https://w3c.github.io/mediacapture-fromelement/#the-canvascapturemediastreamtrack
class CanvasCaptureMediaStreamTrack final : public MediaStreamTrack {
    WEB_WRAPPABLE(CanvasCaptureMediaStreamTrack, MediaStreamTrack);
    GC_DECLARE_ALLOCATOR(CanvasCaptureMediaStreamTrack);

public:
    static GC::Ref<CanvasCaptureMediaStreamTrack> create(CanvasCaptureSource&);
    virtual ~CanvasCaptureMediaStreamTrack() override;

    GC::Ref<HTML::HTMLCanvasElement> canvas() const;
    void request_frame();

private:
    explicit CanvasCaptureMediaStreamTrack(CanvasCaptureSource&);

    virtual GC::Ref<MediaStreamTrack> allocate_clone() const override;
    virtual void visit_edges(Cell::Visitor&) override;

    GC::Ref<CanvasCaptureSource> m_source;
};

}
