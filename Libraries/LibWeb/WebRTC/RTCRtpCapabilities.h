/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Optional.h>
#include <AK/Utf16View.h>
#include <LibWeb/WebRTC/RTCRtpParameters.h>

namespace Web::WebRTC {

enum class RtpDirection {
    Send,
    Receive,
};

// The codecs and header extensions this browser can actually send or receive, for RTCRtpSender.getCapabilities() and
// RTCRtpReceiver.getCapabilities(). Null for a kind other than "audio" or "video".
// https://w3c.github.io/webrtc-pc/#dom-rtcrtpsender-getcapabilities
Optional<RTCRtpCapabilities> rtp_capabilities(Utf16View kind, RtpDirection);

}
