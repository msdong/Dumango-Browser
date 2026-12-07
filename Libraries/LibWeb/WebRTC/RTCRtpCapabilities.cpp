/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibWeb/WebRTC/RTCRtpCapabilities.h>

namespace Web::WebRTC {

// NB: These follow what the WebRTC service negotiates and what the browser can encode and decode: Opus for audio both
//     ways, VP8 for sending video, and VP8 and VP9 (profile 0) for receiving it. Codecs that the media engine could
//     negotiate but the browser cannot decode (H.264, AV1, G.722, PCMU, PCMA) are left out, so that a page never picks
//     one that would arrive as silence or a black picture.
static RTCRtpCodec opus()
{
    RTCRtpCodec codec;
    codec.mime_type = "audio/opus"_utf16;
    codec.clock_rate = 48000;
    codec.channels = 2;
    codec.sdp_fmtp_line = "minptime=10;useinbandfec=1"_utf16;
    return codec;
}

static RTCRtpCodec video(Utf16String mime_type, Optional<Utf16String> sdp_fmtp_line = {})
{
    RTCRtpCodec codec;
    codec.mime_type = move(mime_type);
    codec.clock_rate = 90000;
    codec.sdp_fmtp_line = move(sdp_fmtp_line);
    return codec;
}

static RTCRtpHeaderExtensionCapability header_extension(Utf16String uri)
{
    RTCRtpHeaderExtensionCapability extension;
    extension.uri = move(uri);
    return extension;
}

Optional<RTCRtpCapabilities> rtp_capabilities(Utf16View kind, RtpDirection direction)
{
    // 1. If kind is neither "audio" nor "video", return null.
    bool is_audio = kind == u"audio"sv;
    if (!is_audio && kind != u"video"sv)
        return {};

    // 2. Return a new RTCRtpCapabilities dictionary, with its codecs member initialized to the list of supported codecs
    //    for kind, and its headerExtensions member initialized to the list of supported header extensions for kind.
    RTCRtpCapabilities capabilities;
    if (is_audio) {
        capabilities.codecs.append(opus());
    } else {
        capabilities.codecs.append(video("video/VP8"_utf16));
        if (direction == RtpDirection::Receive)
            capabilities.codecs.append(video("video/VP9"_utf16, "profile-id=0"_utf16));
    }

    for (auto uri : { "urn:ietf:params:rtp-hdrext:sdes:mid"_utf16, "urn:ietf:params:rtp-hdrext:sdes:rtp-stream-id"_utf16, "urn:ietf:params:rtp-hdrext:sdes:repaired-rtp-stream-id"_utf16 })
        capabilities.header_extensions.append(header_extension(move(uri)));
    // The service reports transport-wide congestion control for what it receives.
    if (direction == RtpDirection::Receive)
        capabilities.header_extensions.append(header_extension("http://www.ietf.org/id/draft-holmer-rmcat-transport-wide-cc-extensions-01"_utf16));

    return capabilities;
}

}
