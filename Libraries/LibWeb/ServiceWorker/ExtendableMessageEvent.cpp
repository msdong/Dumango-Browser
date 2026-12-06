/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibGC/Heap.h>
#include <LibJS/Runtime/Array.h>
#include <LibWeb/Bindings/RustInterface.h>
#include <LibWeb/HTML/MessagePort.h>
#include <LibWeb/ServiceWorker/Client.h>
#include <LibWeb/ServiceWorker/ExtendableMessageEvent.h>
#include <LibWeb/ServiceWorker/ServiceWorker.h>

namespace Web::ServiceWorker {

GC_DEFINE_ALLOCATOR(ExtendableMessageEvent);

GC::Ref<ExtendableMessageEvent> ExtendableMessageEvent::create(Utf16FlyString const& event_name, ExtendableMessageEventInit const& event_init, HighResolutionTime::DOMHighResTimeStamp time_stamp)
{
    Source source;
    event_init.source.visit([](Empty) { }, [&](auto const& object) { source = object; });
    Vector<GC::Ref<HTML::MessagePort>> ports;
    ports.ensure_capacity(event_init.ports.size());
    for (auto const& port : event_init.ports)
        ports.unchecked_append(port);
    return GC::Heap::the().allocate<ExtendableMessageEvent>(event_name, event_init, event_init.data, event_init.origin, event_init.last_event_id, move(source), move(ports), time_stamp);
}

GC::Ref<ExtendableMessageEvent> ExtendableMessageEvent::create(Utf16FlyString const& event_name, JS::Value data, Utf16String origin, Source source, Vector<GC::Ref<HTML::MessagePort>> ports, HighResolutionTime::DOMHighResTimeStamp time_stamp)
{
    auto event = GC::Heap::the().allocate<ExtendableMessageEvent>(event_name, ExtendableEventInit {}, data, move(origin), Utf16String {}, move(source), move(ports), time_stamp);
    event->set_is_trusted(true);
    return event;
}

ExtendableMessageEvent::ExtendableMessageEvent(Utf16FlyString const& event_name, ExtendableEventInit const& event_init, JS::Value data, Utf16String origin, Utf16String last_event_id, Source source, Vector<GC::Ref<HTML::MessagePort>> ports, HighResolutionTime::DOMHighResTimeStamp time_stamp)
    : ExtendableEvent(event_name, event_init, time_stamp)
    , m_data(data)
    , m_origin(move(origin))
    , m_last_event_id(move(last_event_id))
    , m_source(move(source))
    , m_ports(move(ports))
{
}

ExtendableMessageEvent::~ExtendableMessageEvent() = default;

void ExtendableMessageEvent::visit_edges(Cell::Visitor& visitor)
{
    Base::visit_edges(visitor);
    visitor.visit(m_data);
    m_source.visit([](Empty) { }, [&](auto const& object) { visitor.visit(object); });
    visitor.visit(m_ports);
    visitor.visit(m_retained_ports_arrays);
}

// https://w3c.github.io/ServiceWorker/#dom-extendablemessageevent-source
JS::Value ExtendableMessageEvent::source(JS::Realm& realm)
{
    // The source attribute must return the value it was initialized to.
    auto& wrapper_world = Bindings::host_defined_wrapper_world(realm);
    return m_source.visit(
        [](Empty) -> JS::Value { return JS::js_null(); },
        [&](auto const& object) -> JS::Value { return Bindings::wrap(wrapper_world, realm, object); });
}

// https://w3c.github.io/ServiceWorker/#dom-extendablemessageevent-ports
JS::Value ExtendableMessageEvent::ports(JS::Realm& realm)
{
    // The ports attribute must return the value it was initialized to: a frozen array, created once.
    auto& wrapper_world = Bindings::host_defined_wrapper_world(realm);
    if (auto array = m_ports_arrays.get(wrapper_world))
        return array.ptr();

    auto array = MUST(JS::Array::create(realm, 0));
    for (size_t index = 0; index < m_ports.size(); ++index)
        MUST(array->create_data_property_or_throw(index, Bindings::wrap(wrapper_world, realm, m_ports[index])));
    MUST(array->set_integrity_level(JS::Object::IntegrityLevel::Frozen));
    m_ports_arrays.set(wrapper_world, array);
    m_retained_ports_arrays.append(array);
    return array;
}

}
