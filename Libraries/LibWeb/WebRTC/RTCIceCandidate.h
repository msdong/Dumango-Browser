/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibWeb/Bindings/RTCIceCandidate.h>
#include <LibWeb/Bindings/RTCIceTransport.h>
#include <LibWeb/Bindings/Wrappable.h>
#include <LibWeb/WebIDL/ExceptionOr.h>

namespace Web::WebRTC {

using Bindings::RTCIceCandidateInit;

class RTCIceCandidate final : public Bindings::GCAllocatedWrappable {
    WEB_WRAPPABLE(RTCIceCandidate, Bindings::GCAllocatedWrappable);
    GC_DECLARE_ALLOCATOR(RTCIceCandidate);

public:
    [[nodiscard]] static GC::Ref<RTCIceCandidate> create(RTCIceCandidateInit const& = {});
    static WebIDL::ExceptionOr<GC::Ref<RTCIceCandidate>> construct_impl(RTCIceCandidateInit const& = {});

    virtual ~RTCIceCandidate() override;

    Utf16String const& candidate() const { return m_init.candidate; }
    Optional<Utf16String> sdp_mid() const { return m_init.sdp_mid; }
    Optional<u16> sdp_m_line_index() const { return m_init.sdp_m_line_index; }
    Optional<Utf16String> username_fragment() const { return m_init.username_fragment; }
    RTCIceCandidateInit to_json() const { return m_init; }
    Optional<Utf16String> const& foundation() const { return m_foundation; }
    Optional<Bindings::RTCIceComponent> component() const { return m_component; }
    Optional<u32> priority() const { return m_priority; }
    Optional<Utf16String> const& address() const { return m_address; }
    Optional<Bindings::RTCIceProtocol> protocol() const { return m_protocol; }
    Optional<u16> port() const { return m_port; }
    Optional<Bindings::RTCIceCandidateType> type() const { return m_type; }
    Optional<Bindings::RTCIceTcpCandidateType> tcp_type() const { return m_tcp_type; }
    Optional<Utf16String> const& related_address() const { return m_related_address; }
    Optional<u16> related_port() const { return m_related_port; }
    Optional<Bindings::RTCIceServerTransportProtocol> relay_protocol() const { return {}; }

private:
    explicit RTCIceCandidate(RTCIceCandidateInit);
    void parse_candidate_attribute();

    RTCIceCandidateInit m_init;
    Optional<Utf16String> m_foundation;
    Optional<Bindings::RTCIceComponent> m_component;
    Optional<u32> m_priority;
    Optional<Utf16String> m_address;
    Optional<Bindings::RTCIceProtocol> m_protocol;
    Optional<u16> m_port;
    Optional<Bindings::RTCIceCandidateType> m_type;
    Optional<Bindings::RTCIceTcpCandidateType> m_tcp_type;
    Optional<Utf16String> m_related_address;
    Optional<u16> m_related_port;
};

}
