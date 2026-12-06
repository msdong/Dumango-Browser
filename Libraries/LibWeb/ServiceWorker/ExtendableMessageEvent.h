/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Variant.h>
#include <AK/Vector.h>
#include <LibJS/Runtime/Array.h>
#include <LibWeb/Bindings/ExtendableMessageEvent.h>
#include <LibWeb/Bindings/WrapperWorld.h>
#include <LibWeb/ServiceWorker/ExtendableEvent.h>

namespace Web::ServiceWorker {

using ExtendableMessageEventInit = Bindings::ExtendableMessageEventInit;

// https://w3c.github.io/ServiceWorker/#extendablemessageevent-interface
class WEB_API ExtendableMessageEvent final : public ExtendableEvent {
    WEB_WRAPPABLE(ExtendableMessageEvent, ExtendableEvent);
    GC_DECLARE_ALLOCATOR(ExtendableMessageEvent);

public:
    using Source = Variant<Empty, GC::Ref<Client>, GC::Ref<ServiceWorker>, GC::Ref<HTML::MessagePort>>;

    [[nodiscard]] static GC::Ref<ExtendableMessageEvent> create(Utf16FlyString const& event_name, ExtendableMessageEventInit const&, HighResolutionTime::DOMHighResTimeStamp);
    // The trusted event the browser fires at a service worker for a message a client posted.
    [[nodiscard]] static GC::Ref<ExtendableMessageEvent> create(Utf16FlyString const& event_name, JS::Value data, Utf16String origin, Source source, Vector<GC::Ref<HTML::MessagePort>> ports, HighResolutionTime::DOMHighResTimeStamp);

    virtual ~ExtendableMessageEvent() override;

    // https://w3c.github.io/ServiceWorker/#dom-extendablemessageevent-data
    JS::Value data() const { return m_data; }
    // https://w3c.github.io/ServiceWorker/#dom-extendablemessageevent-origin
    Utf16String const& origin() const { return m_origin; }
    // https://w3c.github.io/ServiceWorker/#dom-extendablemessageevent-lasteventid
    Utf16String const& last_event_id() const { return m_last_event_id; }
    // https://w3c.github.io/ServiceWorker/#dom-extendablemessageevent-source
    JS::Value source(JS::Realm&);
    // https://w3c.github.io/ServiceWorker/#dom-extendablemessageevent-ports
    JS::Value ports(JS::Realm&);

private:
    ExtendableMessageEvent(Utf16FlyString const& event_name, ExtendableEventInit const&, JS::Value data, Utf16String origin, Utf16String last_event_id, Source source, Vector<GC::Ref<HTML::MessagePort>> ports, HighResolutionTime::DOMHighResTimeStamp);

    virtual void visit_edges(Cell::Visitor&) override;

    JS::Value m_data;
    Utf16String m_origin;
    Utf16String m_last_event_id;
    Source m_source;
    Vector<GC::Ref<HTML::MessagePort>> m_ports;

    // The frozen array that the ports attribute returns, created once for each wrapper world that gets it.
    Bindings::WrapperWorldWeakValueCache<JS::Array> m_ports_arrays;
    Vector<GC::Ref<JS::Array>> m_retained_ports_arrays;
};

}
