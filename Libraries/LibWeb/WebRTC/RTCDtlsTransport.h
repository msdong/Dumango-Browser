/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibWeb/Bindings/RTCDtlsTransport.h>
#include <LibWeb/DOM/EventTarget.h>

namespace Web::WebRTC {

class RTCIceTransport;

// https://w3c.github.io/webrtc-pc/#rtcdtlstransport-interface
class RTCDtlsTransport final : public DOM::EventTarget {
    WEB_WRAPPABLE(RTCDtlsTransport, DOM::EventTarget);
    GC_DECLARE_ALLOCATOR(RTCDtlsTransport);

public:
    [[nodiscard]] static GC::Ref<RTCDtlsTransport> create(GC::Ref<DOM::EventTarget> relevant_global_object, GC::Ref<RTCIceTransport>);
    virtual ~RTCDtlsTransport() override;

    virtual GC::Ptr<Bindings::Wrappable> relevant_global_impl() const override { return m_global_object; }

    GC::Ref<RTCIceTransport> ice_transport() const { return m_ice_transport; }
    Bindings::RTCDtlsTransportState state() const { return m_state; }

    // Updates [[DtlsTransportState]] and fires statechange when it changed.
    void update_state(Bindings::RTCDtlsTransportState);
    // Used when the connection closes: changes the state without firing an event.
    void set_closed() { m_state = Bindings::RTCDtlsTransportState::Closed; }

    void set_onstatechange(WebIDL::CallbackType*);
    WebIDL::CallbackType* onstatechange();
    void set_onerror(WebIDL::CallbackType*);
    WebIDL::CallbackType* onerror();

private:
    RTCDtlsTransport(GC::Ref<DOM::EventTarget> relevant_global_object, GC::Ref<RTCIceTransport>);
    virtual void visit_edges(JS::Cell::Visitor&) override;

    GC::Ref<DOM::EventTarget> m_global_object;
    // [[IceTransport]]
    GC::Ref<RTCIceTransport> m_ice_transport;
    // [[DtlsTransportState]]
    Bindings::RTCDtlsTransportState m_state { Bindings::RTCDtlsTransportState::New };
};

}
