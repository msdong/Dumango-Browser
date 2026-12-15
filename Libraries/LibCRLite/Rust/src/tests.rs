/*
 * Copyright (c) 2026-present, the Dumango developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

use crate::{Filter, Membership, check, signed_payload};
use sha2::{Digest, Sha256};

// NB: Both files hold the same filter, made by Mozilla's clubcard-crlite builder: issuer 01…01 with serials [j, 0x42]
//     for j < 64, of which j < 8 are revoked, and issuer 02…02, stored inverted, of which j < 48 are revoked. Log 07…07
//     is covered from 1000 to 2000.
static V3: &[u8] = include_bytes!("testdata/v3.filter");
static V4: &[u8] = include_bytes!("testdata/v4.filter");
const LOG: [u8; 32] = [7; 32];

fn state(filter: &Filter, issuer: [u8; 32], serial: &[u8], timestamp: u64) -> Membership {
    let hash: [u8; 32] = Sha256::new().chain_update(issuer).chain_update(serial).finalize().into();
    filter.query(&issuer, serial, &hash, &[(LOG, timestamp)])
}

#[test]
fn both_encodings_answer_like_the_builder() {
    for bytes in [V3, V4] {
        let filter = Filter::parse(bytes).expect("filter parses");
        for j in 0..64u8 {
            let expected = |revoked| if revoked { Membership::Revoked } else { Membership::Good };
            assert_eq!(state(&filter, [1; 32], &[j, 0x42], 1500), expected(j < 8));
            assert_eq!(state(&filter, [2; 32], &[j, 0x42], 1500), expected(j < 48));
        }
        assert_eq!(state(&filter, [3; 32], &[0, 0x42], 1500), Membership::NotEnrolled);
        assert_eq!(state(&filter, [1; 32], &[0, 0x42], 2001), Membership::NotCovered);
    }
}

#[test]
fn a_revocation_in_any_filter_counts() {
    let filter = Filter::parse(V4).expect("filter parses");
    let serial = [3u8, 0x42];
    let hash: [u8; 32] = Sha256::new().chain_update([1u8; 32]).chain_update(serial).finalize().into();
    assert_eq!(check(&[&filter, &filter], &[1; 32], &serial, &hash, &[(LOG, 1500)]), Membership::Revoked);
    assert_eq!(check(&[&filter], &[1; 32], &serial, &hash, &[([9; 32], 1500)]), Membership::NotCovered);
}

#[test]
fn damaged_filters_are_refused() {
    for bytes in [V3, V4] {
        for length in 0..bytes.len() {
            assert!(Filter::parse(&bytes[..length]).is_none(), "a filter cut at {length} bytes was taken");
        }
        let mut longer = bytes.to_vec();
        longer.push(0);
        assert!(Filter::parse(&longer).is_none());
    }
    assert!(Filter::parse(&[5, 0]).is_none());
}

#[test]
fn signed_payload_is_canonical() {
    let changeset = br#"{"timestamp": 42, "metadata": {}, "changes": [
        {"id": "b", "z": [1, true, null], "a": "\u00e9\"\n"},
        {"id": "gone", "deleted": true},
        {"id": "a", "last_modified": 7}]}"#;
    let expected = "Content-Signature:\0{\"data\":[{\"id\":\"a\",\"last_modified\":7},{\"a\":\"\\u00e9\\\"\\n\",\"id\":\"b\",\"z\":[1,true,null]}],\"last_modified\":\"42\"}";
    assert_eq!(signed_payload(changeset).as_deref(), Some(expected.as_bytes()));
    assert!(signed_payload(br#"{"changes": []}"#).is_none());
    assert!(signed_payload(br#"{"timestamp": 1, "changes": [{"x": 1}]}"#).is_none());
}
