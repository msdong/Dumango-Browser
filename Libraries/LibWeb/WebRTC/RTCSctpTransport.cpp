/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Math.h>
#include <LibGC/Heap.h>
#include <LibWeb/DOM/Event.h>
#include <LibWeb/HTML/EventNames.h>
#include <LibWeb/HTML/Scripting/Environments.h>
#include <LibWeb/HTML/Scripting/TemporaryExecutionContext.h>
#include <LibWeb/WebRTC/RTCDtlsTransport.h>
#include <LibWeb/WebRTC/RTCSctpTransport.h>

namespace Web::WebRTC {

GC_DEFINE_ALLOCATOR(RTCSctpTransport);

// The largest message the WebRTC helper sends in one piece. It does not change the library's default, which RFC 8841
// also uses when a description has no max-message-size attribute.
static constexpr u64 LOCAL_CAN_SEND_SIZE = 65536;

GC::Ref<RTCSctpTransport> RTCSctpTransport::create(GC::Ref<DOM::EventTarget> relevant_global_object, GC::Ref<RTCDtlsTransport> transport)
{
    return GC::Heap::the().allocate<RTCSctpTransport>(relevant_global_object, transport);
}

RTCSctpTransport::RTCSctpTransport(GC::Ref<DOM::EventTarget> relevant_global_object, GC::Ref<RTCDtlsTransport> transport)
    : m_global_object(relevant_global_object)
    , m_transport(transport)
{
}

RTCSctpTransport::~RTCSctpTransport() = default;

void RTCSctpTransport::visit_edges(JS::Cell::Visitor& visitor)
{
    Base::visit_edges(visitor);
    visitor.visit(m_global_object);
    visitor.visit(m_transport);
}

// Returns the max-message-size attribute of the description's application media section, or 65536 when it has none
// (RFC 8841, section 6.1). A value of 0 means the peer accepts messages of any size.
static u64 remote_max_message_size(StringView sdp)
{
    bool in_application_section = false;
    for (auto line : sdp.lines()) {
        if (line.starts_with("m="sv)) {
            in_application_section = line.starts_with("m=application"sv);
            continue;
        }
        if (!in_application_section || !line.starts_with("a=max-message-size:"sv))
            continue;
        auto value = line.substring_view("a=max-message-size:"sv.length()).trim_whitespace();
        if (auto parsed = value.to_number<u64>(); parsed.has_value())
            return *parsed;
    }
    return 65536;
}

void RTCSctpTransport::update_the_data_max_message_size(StringView remote_sdp)
{
    // 1. Let transport be the RTCSctpTransport object to be updated.
    // 2. Let remoteMaxMessageSize be the value of the "max-message-size" SDP attribute read from the remote
    //    description, as described in [RFC8841] (section 6), or 65536 if the attribute is missing.
    auto remote = remote_max_message_size(remote_sdp);
    // 3. Let canSendSize be the number of bytes that this client can send (i.e. the size of the local send buffer) or
    //    0 if the implementation can handle messages of any size.
    auto can_send = LOCAL_CAN_SEND_SIZE;
    // 4. If both remoteMaxMessageSize and canSendSize are 0, set [[MaxMessageSize]] to the positive Infinity value.
    if (remote == 0 && can_send == 0)
        m_max_message_size = AK::Infinity<double>;
    // 5. Else, if either remoteMaxMessageSize or canSendSize is 0, set [[MaxMessageSize]] to the larger of the two.
    else if (remote == 0 || can_send == 0)
        m_max_message_size = static_cast<double>(max(remote, can_send));
    // 6. Else, set [[MaxMessageSize]] to the smaller of remoteMaxMessageSize or canSendSize.
    else
        m_max_message_size = static_cast<double>(min(remote, can_send));
}

// https://w3c.github.io/webrtc-pc/#sctp-transport-connected
void RTCSctpTransport::set_connected(u16 max_channels)
{
    if (m_state != Bindings::RTCSctpTransportState::Connecting)
        return;
    // 1. Let transport be the RTCSctpTransport object.
    // 2. Set transport.[[SctpTransportState]] to "connected".
    m_state = Bindings::RTCSctpTransportState::Connected;
    // 3. Set transport.[[MaxChannels]] to the minimum of the negotiated amount of incoming and outgoing SCTP streams.
    m_max_channels = max_channels;
    // 4. Fire an event named statechange at transport.
    auto& global = HTML::relevant_global_object(HTML::relevant_window_or_worker_global_scope(*m_global_object));
    HTML::TemporaryExecutionContext context(HTML::relevant_realm(global));
    dispatch_event(DOM::Event::create(global, HTML::EventNames::statechange));
}

void RTCSctpTransport::set_onstatechange(WebIDL::CallbackType* cb) { set_event_handler_attribute(HTML::EventNames::statechange, cb); }
WebIDL::CallbackType* RTCSctpTransport::onstatechange() { return event_handler_attribute(HTML::EventNames::statechange); }

}
