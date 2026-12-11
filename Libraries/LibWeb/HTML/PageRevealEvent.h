/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/FlyString.h>
#include <AK/Utf16FlyString.h>
#include <AK/Utf16String.h>
#include <LibJS/Forward.h>
#include <LibWeb/Bindings/PageRevealEvent.h>
#include <LibWeb/DOM/Event.h>
#include <LibWebCommon/HighResolutionTime/DOMHighResTimeStamp.h>

namespace Web::ViewTransition {

class ViewTransition;

}

namespace Web::HTML {

using PageRevealEventInit = Bindings::PageRevealEventInit;

class PageRevealEvent final : public DOM::Event {
    WEB_WRAPPABLE(PageRevealEvent, DOM::Event);
    GC_DECLARE_ALLOCATOR(PageRevealEvent);

public:
    [[nodiscard]] static GC::Ref<PageRevealEvent> create(FlyString const& event_name, PageRevealEventInit const&, HighResolutionTime::DOMHighResTimeStamp);
    [[nodiscard]] static GC::Ref<PageRevealEvent> create(Utf16String const& event_name, PageRevealEventInit const&, HighResolutionTime::DOMHighResTimeStamp);
    [[nodiscard]] static GC::Ref<PageRevealEvent> create(Utf16FlyString const& event_name, PageRevealEventInit const&, HighResolutionTime::DOMHighResTimeStamp);

    virtual ~PageRevealEvent() override;

    GC::Ptr<ViewTransition::ViewTransition> view_transition() const { return m_view_transition; }
    static constexpr size_t view_transition_offset() { return offsetof(PageRevealEvent, m_view_transition); }

private:
    PageRevealEvent(FlyString const& event_name, PageRevealEventInit const&, HighResolutionTime::DOMHighResTimeStamp);
    PageRevealEvent(Utf16FlyString const& event_name, PageRevealEventInit const&, HighResolutionTime::DOMHighResTimeStamp);

    virtual void visit_edges(GC::Cell::Visitor&) override;

    GC::Ptr<ViewTransition::ViewTransition> m_view_transition;
};

}
