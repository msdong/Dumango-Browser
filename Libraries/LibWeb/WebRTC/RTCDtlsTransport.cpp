/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibGC/Heap.h>
#include <LibWeb/DOM/Event.h>
#include <LibWeb/HTML/EventNames.h>
#include <LibWeb/HTML/Scripting/Environments.h>
#include <LibWeb/HTML/Scripting/TemporaryExecutionContext.h>
#include <LibWeb/WebRTC/RTCDtlsTransport.h>
#include <LibWeb/WebRTC/RTCIceTransport.h>

namespace Web::WebRTC {

GC_DEFINE_ALLOCATOR(RTCDtlsTransport);

GC::Ref<RTCDtlsTransport> RTCDtlsTransport::create(GC::Ref<DOM::EventTarget> relevant_global_object, GC::Ref<RTCIceTransport> ice_transport)
{
    return GC::Heap::the().allocate<RTCDtlsTransport>(relevant_global_object, ice_transport);
}

RTCDtlsTransport::RTCDtlsTransport(GC::Ref<DOM::EventTarget> relevant_global_object, GC::Ref<RTCIceTransport> ice_transport)
    : m_global_object(relevant_global_object)
    , m_ice_transport(ice_transport)
{
}

RTCDtlsTransport::~RTCDtlsTransport() = default;

void RTCDtlsTransport::visit_edges(JS::Cell::Visitor& visitor)
{
    Base::visit_edges(visitor);
    visitor.visit(m_global_object);
    visitor.visit(m_ice_transport);
}

void RTCDtlsTransport::update_state(Bindings::RTCDtlsTransportState state)
{
    if (m_state == state || m_state == Bindings::RTCDtlsTransportState::Closed)
        return;
    m_state = state;
    auto& global = HTML::relevant_global_object(HTML::relevant_window_or_worker_global_scope(*m_global_object));
    HTML::TemporaryExecutionContext context(HTML::relevant_realm(global));
    dispatch_event(DOM::Event::create(global, HTML::EventNames::statechange));
}

void RTCDtlsTransport::set_onstatechange(WebIDL::CallbackType* cb) { set_event_handler_attribute(HTML::EventNames::statechange, cb); }
WebIDL::CallbackType* RTCDtlsTransport::onstatechange() { return event_handler_attribute(HTML::EventNames::statechange); }
void RTCDtlsTransport::set_onerror(WebIDL::CallbackType* cb) { set_event_handler_attribute(HTML::EventNames::error, cb); }
WebIDL::CallbackType* RTCDtlsTransport::onerror() { return event_handler_attribute(HTML::EventNames::error); }

}
