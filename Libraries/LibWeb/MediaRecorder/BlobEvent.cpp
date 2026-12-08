/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibGC/Heap.h>
#include <LibWeb/MediaRecorder/BlobEvent.h>

namespace Web::MediaRecorder {

GC_DEFINE_ALLOCATOR(BlobEvent);

GC::Ref<BlobEvent> BlobEvent::create(Utf16FlyString const& event_name, BlobEventInit const& event_init, HighResolutionTime::DOMHighResTimeStamp time_stamp)
{
    return GC::Heap::the().allocate<BlobEvent>(event_name, event_init, time_stamp);
}

// https://w3c.github.io/mediacapture-record/#blobevent-section
BlobEvent::BlobEvent(Utf16FlyString const& event_name, BlobEventInit const& event_init, HighResolutionTime::DOMHighResTimeStamp time_stamp)
    : DOM::Event(event_name, event_init, time_stamp)
    , m_data(event_init.data)
    , m_timecode(event_init.timecode.value_or(0))
{
}

BlobEvent::~BlobEvent() = default;

void BlobEvent::visit_edges(GC::Cell::Visitor& visitor)
{
    Base::visit_edges(visitor);
    visitor.visit(m_data);
}

}
