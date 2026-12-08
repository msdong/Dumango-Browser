/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibWeb/Bindings/BlobEvent.h>
#include <LibWeb/DOM/Event.h>
#include <LibWeb/FileAPI/Blob.h>

namespace Web::MediaRecorder {

using BlobEventInit = Bindings::BlobEventInit;

// https://w3c.github.io/mediacapture-record/#blobevent-section
class BlobEvent final : public DOM::Event {
    WEB_WRAPPABLE(BlobEvent, DOM::Event);
    GC_DECLARE_ALLOCATOR(BlobEvent);

public:
    [[nodiscard]] static GC::Ref<BlobEvent> create(Utf16FlyString const& event_name, BlobEventInit const&, HighResolutionTime::DOMHighResTimeStamp);
    static GC::Ref<BlobEvent> create_for_constructor(Utf16String const& type, BlobEventInit const& init, HighResolutionTime::DOMHighResTimeStamp time_stamp) { return create(Utf16FlyString { type }, init, time_stamp); }

    virtual ~BlobEvent() override;

    GC::Ref<FileAPI::Blob> data() const { return m_data; }
    HighResolutionTime::DOMHighResTimeStamp timecode() const { return m_timecode; }

private:
    BlobEvent(Utf16FlyString const& event_name, BlobEventInit const&, HighResolutionTime::DOMHighResTimeStamp);

    virtual void visit_edges(GC::Cell::Visitor&) override;

    GC::Ref<FileAPI::Blob> m_data;
    HighResolutionTime::DOMHighResTimeStamp m_timecode { 0 };
};

}
