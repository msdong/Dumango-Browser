/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibWeb/Bindings/RTCIceTransport.h>
#include <LibWeb/DOM/EventTarget.h>

namespace Web::WebRTC {

// https://w3c.github.io/webrtc-pc/#rtcicetransport-interface
class RTCIceTransport final : public DOM::EventTarget {
    WEB_WRAPPABLE(RTCIceTransport, DOM::EventTarget);
    GC_DECLARE_ALLOCATOR(RTCIceTransport);

public:
    [[nodiscard]] static GC::Ref<RTCIceTransport> create(GC::Ref<DOM::EventTarget> relevant_global_object);
    virtual ~RTCIceTransport() override;

    virtual GC::Ptr<Bindings::Wrappable> relevant_global_impl() const override { return m_global_object; }

    Bindings::RTCIceComponent component() const { return Bindings::RTCIceComponent::Rtp; }
    Bindings::RTCIceTransportState state() const { return m_state; }
    Bindings::RTCIceGathererState gathering_state() const { return m_gathering_state; }

    // Updates [[IceTransportState]] and fires statechange when it changed.
    void update_state(Bindings::RTCIceTransportState);
    // Updates [[IceGathererState]] and fires gatheringstatechange when it changed.
    void update_gathering_state(Bindings::RTCIceGathererState);
    // Used when the connection closes: changes the state without firing an event.
    void set_closed() { m_state = Bindings::RTCIceTransportState::Closed; }

    void set_onstatechange(WebIDL::CallbackType*);
    WebIDL::CallbackType* onstatechange();
    void set_ongatheringstatechange(WebIDL::CallbackType*);
    WebIDL::CallbackType* ongatheringstatechange();
    void set_onselectedcandidatepairchange(WebIDL::CallbackType*);
    WebIDL::CallbackType* onselectedcandidatepairchange();

private:
    explicit RTCIceTransport(GC::Ref<DOM::EventTarget> relevant_global_object);
    virtual void visit_edges(JS::Cell::Visitor&) override;

    GC::Ref<DOM::EventTarget> m_global_object;
    Bindings::RTCIceTransportState m_state { Bindings::RTCIceTransportState::New };
    Bindings::RTCIceGathererState m_gathering_state { Bindings::RTCIceGathererState::New };
};

}
