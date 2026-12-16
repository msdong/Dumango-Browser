/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/AllOf.h>
#include <AK/CharacterTypes.h>
#include <LibGC/Heap.h>
#include <LibWeb/WebRTC/RTCIceCandidate.h>

namespace Web::WebRTC {

GC_DEFINE_ALLOCATOR(RTCIceCandidate);

GC::Ref<RTCIceCandidate> RTCIceCandidate::create(RTCIceCandidateInit const& init)
{
    return GC::Heap::the().allocate<RTCIceCandidate>(init);
}

// https://w3c.github.io/webrtc-pc/#dom-rtcicecandidate-constructor
WebIDL::ExceptionOr<GC::Ref<RTCIceCandidate>> RTCIceCandidate::construct_impl(RTCIceCandidateInit const& init)
{
    // 1. If both the sdpMid and sdpMLineIndex entries of candidateInitDict are null, throw a TypeError.
    if (!init.sdp_mid.has_value() && !init.sdp_m_line_index.has_value())
        return WebIDL::SimpleException { WebIDL::SimpleExceptionType::TypeError, "sdpMid and sdpMLineIndex are both null"_utf16 };
    return create(init);
}

RTCIceCandidate::RTCIceCandidate(RTCIceCandidateInit init)
    : m_init(move(init))
{
    parse_candidate_attribute();
}

static Optional<u16> parse_port(StringView value)
{
    auto port = value.to_number<u32>();
    if (!port.has_value() || *port > 65535)
        return {};
    return static_cast<u16>(*port);
}

// https://w3c.github.io/webrtc-pc/#dom-rtcicecandidate-constructor steps 3 to 5
// https://www.rfc-editor.org/rfc/rfc8839#section-5.1
// candidate-attribute = "candidate" ":" foundation SP component-id SP transport SP priority SP connection-address SP
//                       port SP "typ" SP cand-type [SP "raddr" SP rel-addr] [SP "rport" SP rel-port]
//                       *(SP cand-extension)
// If the string does not parse, or a field holds a value the attribute cannot have, all attributes stay null.
void RTCIceCandidate::parse_candidate_attribute()
{
    auto text = m_init.candidate.to_utf8();
    StringView view = text;
    if (!view.starts_with("candidate:"sv, CaseSensitivity::CaseInsensitive))
        return;
    // Fields are separated by exactly one space, so an empty field does not parse.
    auto fields = view.substring_view(10).split_view(' ', SplitBehavior::KeepEmpty);
    if (fields.size() < 8 || !fields[6].equals_ignoring_ascii_case("typ"sv))
        return;
    for (auto field : fields) {
        if (field.is_empty())
            return;
    }

    // foundation = 1*32ice-char, ice-char = ALPHA / DIGIT / "+" / "/"
    if (fields[0].length() > 32 || !all_of(fields[0], [](char c) { return is_ascii_alphanumeric(c) || c == '+' || c == '/'; }))
        return;

    Bindings::RTCIceComponent component;
    if (fields[1] == "1"sv)
        component = Bindings::RTCIceComponent::Rtp;
    else if (fields[1] == "2"sv)
        component = Bindings::RTCIceComponent::Rtcp;
    else
        return;

    Bindings::RTCIceProtocol protocol;
    if (fields[2].equals_ignoring_ascii_case("udp"sv))
        protocol = Bindings::RTCIceProtocol::Udp;
    else if (fields[2].equals_ignoring_ascii_case("tcp"sv))
        protocol = Bindings::RTCIceProtocol::Tcp;
    else
        return;

    // RFC 8445 section 5.1.2: the priority is a positive integer between 1 and 2^31 - 1.
    auto priority = fields[3].to_number<u32>();
    auto port = parse_port(fields[5]);
    if (!priority.has_value() || *priority == 0 || *priority > 0x7fffffffu || !port.has_value())
        return;

    Bindings::RTCIceCandidateType type;
    if (fields[7].equals_ignoring_ascii_case("host"sv))
        type = Bindings::RTCIceCandidateType::Host;
    else if (fields[7].equals_ignoring_ascii_case("srflx"sv))
        type = Bindings::RTCIceCandidateType::Srflx;
    else if (fields[7].equals_ignoring_ascii_case("prflx"sv))
        type = Bindings::RTCIceCandidateType::Prflx;
    else if (fields[7].equals_ignoring_ascii_case("relay"sv))
        type = Bindings::RTCIceCandidateType::Relay;
    else
        return;

    size_t next = 8;
    Optional<StringView> related_address;
    Optional<u16> related_port;
    // RFC 8839 section 5.1: raddr and rport come together, and every candidate but a host candidate has them.
    if (next + 1 < fields.size() && fields[next] == "raddr"sv) {
        related_address = fields[next + 1];
        next += 2;
        if (next + 1 >= fields.size() || fields[next] != "rport"sv)
            return;
        related_port = parse_port(fields[next + 1]);
        if (!related_port.has_value())
            return;
        next += 2;
    }
    if (type != Bindings::RTCIceCandidateType::Host && !related_address.has_value())
        return;

    // RFC 6544 section 4.5: a TCP candidate names its tcptype right after them; only a relayed one may leave it out.
    Optional<Bindings::RTCIceTcpCandidateType> tcp_type;
    if (next < fields.size() && fields[next] == "tcptype"sv) {
        if (next + 1 >= fields.size())
            return;
        auto value = fields[next + 1];
        if (value.equals_ignoring_ascii_case("active"sv))
            tcp_type = Bindings::RTCIceTcpCandidateType::Active;
        else if (value.equals_ignoring_ascii_case("passive"sv))
            tcp_type = Bindings::RTCIceTcpCandidateType::Passive;
        else if (value.equals_ignoring_ascii_case("so"sv))
            tcp_type = Bindings::RTCIceTcpCandidateType::So;
        else
            return;
        next += 2;
    }
    if (protocol == Bindings::RTCIceProtocol::Tcp && type != Bindings::RTCIceCandidateType::Relay && !tcp_type.has_value())
        return;
    // Extensions are name and value pairs.
    if ((fields.size() - next) % 2 != 0)
        return;

    m_foundation = Utf16String::from_utf8(fields[0]);
    m_component = component;
    m_priority = priority;
    m_address = Utf16String::from_utf8(fields[4]);
    m_protocol = protocol;
    m_port = port;
    m_type = type;
    // tcpType is only meaningful for TCP candidates.
    if (protocol == Bindings::RTCIceProtocol::Tcp)
        m_tcp_type = tcp_type;
    if (related_address.has_value())
        m_related_address = Utf16String::from_utf8(*related_address);
    m_related_port = related_port;
}

RTCIceCandidate::~RTCIceCandidate() = default;

}
