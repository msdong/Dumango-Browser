/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibGC/Heap.h>
#include <LibWeb/HTML/PageRevealEvent.h>
#include <LibWeb/ViewTransition/ViewTransition.h>

namespace Web::HTML {

GC_DEFINE_ALLOCATOR(PageRevealEvent);

GC::Ref<PageRevealEvent> PageRevealEvent::create(FlyString const& event_name, PageRevealEventInit const& event_init, HighResolutionTime::DOMHighResTimeStamp time_stamp)
{
    return GC::Heap::the().allocate<PageRevealEvent>(event_name, event_init, time_stamp);
}

GC::Ref<PageRevealEvent> PageRevealEvent::create(Utf16String const& event_name, PageRevealEventInit const& event_init, HighResolutionTime::DOMHighResTimeStamp time_stamp)
{
    return GC::Heap::the().allocate<PageRevealEvent>(Utf16FlyString::from_utf16(event_name.utf16_view()), event_init, time_stamp);
}

GC::Ref<PageRevealEvent> PageRevealEvent::create(Utf16FlyString const& event_name, PageRevealEventInit const& event_init, HighResolutionTime::DOMHighResTimeStamp time_stamp)
{
    return GC::Heap::the().allocate<PageRevealEvent>(event_name, event_init, time_stamp);
}

PageRevealEvent::PageRevealEvent(FlyString const& event_name, PageRevealEventInit const& event_init, HighResolutionTime::DOMHighResTimeStamp time_stamp)
    : DOM::Event(event_name, event_init, time_stamp)
    , m_view_transition(event_init.view_transition)
{
}

PageRevealEvent::PageRevealEvent(Utf16FlyString const& event_name, PageRevealEventInit const& event_init, HighResolutionTime::DOMHighResTimeStamp time_stamp)
    : DOM::Event(event_name, event_init, time_stamp)
    , m_view_transition(event_init.view_transition)
{
}

PageRevealEvent::~PageRevealEvent() = default;

void PageRevealEvent::visit_edges(GC::Cell::Visitor& visitor)
{
    Base::visit_edges(visitor);
    visitor.visit(m_view_transition);
}

}
