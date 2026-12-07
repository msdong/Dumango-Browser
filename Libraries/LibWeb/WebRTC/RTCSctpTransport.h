/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibWeb/Bindings/RTCSctpTransport.h>
#include <LibWeb/DOM/EventTarget.h>

namespace Web::WebRTC {

class RTCDtlsTransport;

// https://w3c.github.io/webrtc-pc/#rtcsctptransport-interface
class RTCSctpTransport final : public DOM::EventTarget {
    WEB_WRAPPABLE(RTCSctpTransport, DOM::EventTarget);
    GC_DECLARE_ALLOCATOR(RTCSctpTransport);

public:
    [[nodiscard]] static GC::Ref<RTCSctpTransport> create(GC::Ref<DOM::EventTarget> relevant_global_object, GC::Ref<RTCDtlsTransport>);
    virtual ~RTCSctpTransport() override;

    virtual GC::Ptr<Bindings::Wrappable> relevant_global_impl() const override { return m_global_object; }

    GC::Ref<RTCDtlsTransport> transport() const { return m_transport; }
    Bindings::RTCSctpTransportState state() const { return m_state; }
    double max_message_size() const { return m_max_message_size; }
    Optional<u16> max_channels() const { return m_max_channels; }

    // https://w3c.github.io/webrtc-pc/#dfn-update-the-data-max-message-size
    void update_the_data_max_message_size(StringView remote_sdp);

    // Runs the steps for an SCTP association that has been established.
    void set_connected(u16 max_channels);
    // Used when the connection closes: changes the state without firing an event.
    void set_closed() { m_state = Bindings::RTCSctpTransportState::Closed; }

    void set_onstatechange(WebIDL::CallbackType*);
    WebIDL::CallbackType* onstatechange();

private:
    RTCSctpTransport(GC::Ref<DOM::EventTarget> relevant_global_object, GC::Ref<RTCDtlsTransport>);
    virtual void visit_edges(JS::Cell::Visitor&) override;

    GC::Ref<DOM::EventTarget> m_global_object;
    // [[Transport]]
    GC::Ref<RTCDtlsTransport> m_transport;
    // [[SctpTransportState]]
    Bindings::RTCSctpTransportState m_state { Bindings::RTCSctpTransportState::Connecting };
    // [[MaxMessageSize]]
    double m_max_message_size { 65536 };
    // [[MaxChannels]]
    Optional<u16> m_max_channels;
};

}
