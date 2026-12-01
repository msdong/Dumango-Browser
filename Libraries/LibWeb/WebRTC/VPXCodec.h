/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/Error.h>
#include <AK/NonnullOwnPtr.h>
#include <AK/Optional.h>
#include <AK/Vector.h>
#include <AK/kmalloc.h>
#include <LibCore/AnonymousBuffer.h>
#include <LibGfx/Size.h>

namespace Web::WebRTC {

// Whether the browser was built with libvpx, which encodes the video a call sends and decodes the video it receives.
bool vpx_is_available();

// Encodes BGRx frames as VP8, the codec every WebRTC peer can decode, at a bitrate fit for a call.
class VP8Encoder {
public:
    AK_ALLOC_WITH_KMALLOC;

    static ErrorOr<NonnullOwnPtr<VP8Encoder>> create(Gfx::IntSize, u32 frame_rate, u32 bitrate_kbps);
    ~VP8Encoder();

    Gfx::IntSize size() const { return m_size; }
    // The frames VP8 makes of one picture, each a whole frame for the RTP packetizer.
    ErrorOr<Vector<ByteBuffer>> encode(ReadonlyBytes bgrx_pixels, size_t pitch, bool force_keyframe);

private:
    VP8Encoder(Gfx::IntSize, void* context, void* image);

    Gfx::IntSize m_size;
    void* m_context { nullptr };
    void* m_image { nullptr };
    i64 m_frame_index { 0 };
};

// Decodes VP8 or VP9 frames of a remote peer into BGRx pixels in shared memory, ready to show.
class VPXDecoder {
public:
    AK_ALLOC_WITH_KMALLOC;

    enum class Codec : u8 {
        VP8,
        VP9,
    };

    static ErrorOr<NonnullOwnPtr<VPXDecoder>> create(Codec);
    ~VPXDecoder();

    struct Frame {
        Core::AnonymousBuffer pixels;
        Gfx::IntSize size;
    };
    // A frame that completes no picture (or one the decoder can't read) gives nothing.
    ErrorOr<Optional<Frame>> decode(ReadonlyBytes);

private:
    explicit VPXDecoder(void* context);

    void* m_context { nullptr };
};

}
