/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Optional.h>
#include <AK/String.h>
#include <AK/StringView.h>

namespace Web::WebRTC {

// https://w3c.github.io/webrtc-pc/#dom-rtcpeerconnectioniceevent-candidate
// A gathered candidate is also added to the local description, so a page that sends its description only once
// gathering is complete (without trickle ICE) gives the peer the candidates in it.
// Returns the description with the candidate in the media section it was gathered for, or nothing if it has no such
// section or the candidate belongs to another ICE generation.
Optional<String> add_candidate_to_local_description(StringView sdp, StringView candidate, Optional<StringView> sdp_mid, Optional<u32> sdp_mline_index);

// https://w3c.github.io/webrtc-pc/#dom-rtcicecandidate-sdpmid
// The media stream identification tag of the section at the index, which the gatherer may leave out of a candidate.
Optional<String> mid_of_section(StringView sdp, u32 sdp_mline_index);

// Once gathering is complete, every media section of the description says so with a=end-of-candidates.
Optional<String> add_end_of_candidates_to_local_description(StringView sdp);

}
