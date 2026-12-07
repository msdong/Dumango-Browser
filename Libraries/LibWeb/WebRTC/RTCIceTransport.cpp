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
#include <LibWeb/WebRTC/RTCIceTransport.h>

namespace Web::WebRTC {

GC_DEFINE_ALLOCATOR(RTCIceTransport);

GC::Ref<RTCIceTransport> RTCIceTransport::create(GC::Ref<DOM::EventTarget> relevant_global_object)
{
    return GC::Heap::the().allocate<RTCIceTransport>(relevant_global_object);
}

RTCIceTransport::RTCIceTransport(GC::Ref<DOM::EventTarget> relevant_global_object)
    : m_global_object(relevant_global_object)
{
}

RTCIceTransport::~RTCIceTransport() = default;

void RTCIceTransport::visit_edges(JS::Cell::Visitor& visitor)
{
    Base::visit_edges(visitor);
    visitor.visit(m_global_object);
}

void RTCIceTransport::update_state(Bindings::RTCIceTransportState state)
{
    if (m_state == state || m_state == Bindings::RTCIceTransportState::Closed)
        return;
    m_state = state;
    auto& global = HTML::relevant_global_object(HTML::relevant_window_or_worker_global_scope(*m_global_object));
    HTML::TemporaryExecutionContext context(HTML::relevant_realm(global));
    dispatch_event(DOM::Event::create(global, HTML::EventNames::statechange));
}

void RTCIceTransport::update_gathering_state(Bindings::RTCIceGathererState state)
{
    if (m_gathering_state == state || m_state == Bindings::RTCIceTransportState::Closed)
        return;
    m_gathering_state = state;
    auto& global = HTML::relevant_global_object(HTML::relevant_window_or_worker_global_scope(*m_global_object));
    HTML::TemporaryExecutionContext context(HTML::relevant_realm(global));
    dispatch_event(DOM::Event::create(global, HTML::EventNames::gatheringstatechange));
}

void RTCIceTransport::set_onstatechange(WebIDL::CallbackType* cb) { set_event_handler_attribute(HTML::EventNames::statechange, cb); }
WebIDL::CallbackType* RTCIceTransport::onstatechange() { return event_handler_attribute(HTML::EventNames::statechange); }
void RTCIceTransport::set_ongatheringstatechange(WebIDL::CallbackType* cb) { set_event_handler_attribute(HTML::EventNames::gatheringstatechange, cb); }
WebIDL::CallbackType* RTCIceTransport::ongatheringstatechange() { return event_handler_attribute(HTML::EventNames::gatheringstatechange); }
void RTCIceTransport::set_onselectedcandidatepairchange(WebIDL::CallbackType* cb) { set_event_handler_attribute(HTML::EventNames::selectedcandidatepairchange, cb); }
WebIDL::CallbackType* RTCIceTransport::onselectedcandidatepairchange() { return event_handler_attribute(HTML::EventNames::selectedcandidatepairchange); }

}
