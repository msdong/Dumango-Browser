/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/Function.h>
#include <AK/StringView.h>

// The few HTTP/2 frames the test servers need.
namespace HTTP2Frames {

inline constexpr auto client_preface = "PRI * HTTP/2.0\r\n\r\nSM\r\n\r\n"sv;
inline constexpr u8 frame_type_data = 0x0;
inline constexpr u8 frame_type_headers = 0x1;
inline constexpr u8 frame_type_rst_stream = 0x3;
inline constexpr u8 frame_type_settings = 0x4;
inline constexpr u8 frame_type_goaway = 0x7;
inline constexpr u8 flag_end_stream = 0x1;
inline constexpr u8 flag_ack = 0x1;
inline constexpr u8 flag_end_headers = 0x4;

inline void append_frame(ByteBuffer& buffer, u8 type, u8 flags, u32 stream_id, ReadonlyBytes payload)
{
    u8 header[9] = {
        static_cast<u8>(payload.size() >> 16), static_cast<u8>(payload.size() >> 8), static_cast<u8>(payload.size()),
        type, flags,
        static_cast<u8>(stream_id >> 24), static_cast<u8>(stream_id >> 16), static_cast<u8>(stream_id >> 8), static_cast<u8>(stream_id)
    };
    buffer.append(header, sizeof(header));
    buffer.append(payload);
}

// HPACK: a literal field without indexing, with a literal name (RFC 7541, section 6.2.2).
inline void append_literal_field(ByteBuffer& block, StringView name, StringView value)
{
    block.append(0x00);
    block.append(static_cast<u8>(name.length()));
    block.append(name.bytes());
    block.append(static_cast<u8>(value.length()));
    block.append(value.bytes());
}

// Splits what a client sent into frames.
class FrameReader {
public:
    void append(ReadonlyBytes bytes) { m_received.append(bytes); }

    void for_each_new_frame(Function<void(u8 type, u8 flags, u32 stream_id)> const& callback)
    {
        if (m_offset == 0) {
            if (m_received.size() < client_preface.length())
                return;
            m_offset = client_preface.length();
        }
        while (m_received.size() >= m_offset + 9) {
            auto const* header = m_received.data() + m_offset;
            size_t length = (header[0] << 16) | (header[1] << 8) | header[2];
            if (m_received.size() < m_offset + 9 + length)
                return;
            auto stream_id = (static_cast<u32>(header[5]) << 24) | (header[6] << 16) | (header[7] << 8) | header[8];
            m_offset += 9 + length;
            callback(m_received[m_offset - 9 - length + 3], m_received[m_offset - 9 - length + 4], stream_id);
        }
    }

private:
    ByteBuffer m_received;
    size_t m_offset { 0 };
};

}
