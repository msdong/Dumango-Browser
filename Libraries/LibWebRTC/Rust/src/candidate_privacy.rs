/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Keeps local addresses out of what pages see of ICE candidates when host candidates carry mDNS names.
//!
//! A server reflexive or relayed candidate names its base, the local address it was gathered from, as its related
//! address. Like Chromium and Firefox, pages without capture permission get 0.0.0.0 and port 0 in its place, which
//! RFC 8839 allows, since nothing in ICE processing uses it.
//! https://datatracker.ietf.org/doc/html/draft-ietf-mmusic-mdns-ice-candidates#section-3.1.2.2

const REDACTED_ADDRESS: &str = "0.0.0.0";
const REDACTED_PORT: &str = "0";

/// The candidate attribute value (with or without the "candidate:" prefix) with its related address redacted.
pub fn redact_candidate(candidate: &str) -> String {
    let mut fields: Vec<&str> = candidate.split(' ').collect();
    for index in 0..fields.len().saturating_sub(1) {
        match fields[index] {
            "raddr" => fields[index + 1] = REDACTED_ADDRESS,
            "rport" => fields[index + 1] = REDACTED_PORT,
            _ => {}
        }
    }
    fields.join(" ")
}

/// The session description with the related addresses of its candidate lines redacted.
pub fn redact_sdp(sdp: &str) -> String {
    if !sdp.contains(" raddr ") {
        return sdp.to_owned();
    }
    let mut redacted = String::with_capacity(sdp.len());
    for line in sdp.split_inclusive('\n') {
        if let Some(candidate) = line.strip_prefix("a=candidate:") {
            let (value, ending) = split_line_ending(candidate);
            redacted.push_str("a=candidate:");
            redacted.push_str(&redact_candidate(value));
            redacted.push_str(ending);
        } else {
            redacted.push_str(line);
        }
    }
    redacted
}

fn split_line_ending(line: &str) -> (&str, &str) {
    let trimmed = line.trim_end_matches(['\r', '\n']);
    (trimmed, &line[trimmed.len()..])
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn redacts_the_related_address_of_reflexive_candidates() {
        assert_eq!(
            redact_candidate("candidate:1663707545 1 udp 1694498815 203.0.113.7 49181 typ srflx raddr 192.168.1.20 rport 49181"),
            "candidate:1663707545 1 udp 1694498815 203.0.113.7 49181 typ srflx raddr 0.0.0.0 rport 0"
        );
    }

    #[test]
    fn leaves_host_candidates_alone() {
        let host = "candidate:2078388838 1 udp 2130706431 f3ac1844-8fe0-41ba-bf5d-4d7da1cdcfaa.local 35266 typ host";
        assert_eq!(redact_candidate(host), host);
    }

    #[test]
    fn redacts_candidate_lines_of_a_description_only() {
        let sdp = "v=0\r\na=ice-ufrag:raddr\r\na=candidate:1 1 udp 1 203.0.113.7 5 typ relay raddr 198.51.100.2 rport 6\r\na=end-of-candidates\r\n";
        assert_eq!(
            redact_sdp(sdp),
            "v=0\r\na=ice-ufrag:raddr\r\na=candidate:1 1 udp 1 203.0.113.7 5 typ relay raddr 0.0.0.0 rport 0\r\na=end-of-candidates\r\n"
        );
    }
}
