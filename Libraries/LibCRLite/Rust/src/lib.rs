/*
 * Copyright (c) 2026-present, the Dumango developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Revocation checks against Mozilla's CRLite filters, as Firefox makes them.

#[cfg(feature = "allocator")]
extern crate ladybird_allocator;

#[path = "../../../RustDemangle.rs"]
mod rust_demangle;

#[path = "../../../RustPanic.rs"]
mod rust_panic;

mod canonical;
mod filter;
mod reader;
#[cfg(test)]
mod tests;

pub use canonical::signed_payload;
pub use filter::{Filter, Membership};

/// Firefox's security.pki.crlite_timestamps_for_coverage: how many timestamps of a certificate a filter must cover.
pub const TIMESTAMPS_FOR_COVERAGE: usize = 1;

/// The state of a certificate over a full filter and its deltas, as Firefox combines them: a revocation in any filter
/// counts, else a filter that knows the certificate as good.
pub fn check(filters: &[&Filter], issuer: &[u8; 32], serial: &[u8], issuer_serial_hash: &[u8; 32], timestamps: &[([u8; 32], u64)]) -> Membership {
    let mut good = false;
    let mut enrolled = false;
    for filter in filters {
        let covered = timestamps.iter().filter(|(log_id, timestamp)| filter.covers(log_id, *timestamp)).count();
        if covered < TIMESTAMPS_FOR_COVERAGE {
            continue;
        }
        match filter.query(issuer, serial, issuer_serial_hash, timestamps) {
            Membership::Revoked => return Membership::Revoked,
            Membership::Good => good = true,
            Membership::NotEnrolled => enrolled = true,
            Membership::NotCovered => {}
        }
    }
    if good {
        Membership::Good
    } else if enrolled {
        Membership::NotEnrolled
    } else {
        Membership::NotCovered
    }
}

#[repr(C)]
pub struct CRLiteTimestamp {
    pub log_id: [u8; 32],
    pub timestamp: u64,
}

#[repr(u8)]
pub enum CRLiteStatus {
    Good = 0,
    Revoked = 1,
    NotEnrolled = 2,
    NotCovered = 3,
}

/// # Safety
/// `data` must stay valid and unchanged for as long as the returned filter lives.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn crlite_filter_parse(data: *const u8, length: usize) -> *mut Filter<'static> {
        // SAFETY: The caller keeps the mapping alive and unchanged while the filter lives.
    let bytes: &'static [u8] = unsafe { ak::slice_from_raw_parts(data, length) };
    Filter::parse(bytes).map_or(std::ptr::null_mut(), |filter| Box::into_raw(Box::new(filter)))
}

/// # Safety
/// `filter` must come from `crlite_filter_parse` and not be used afterwards.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn crlite_filter_free(filter: *mut Filter<'static>) {
    if !filter.is_null() {
        // SAFETY: The filter was boxed by crlite_filter_parse.
        drop(unsafe { Box::from_raw(filter) });
    }
}

/// # Safety
/// All pointers must be valid for their lengths; `filters` holds `filter_count` filters from `crlite_filter_parse`.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn crlite_check(
    filters: *const *const Filter<'static>,
    filter_count: usize,
    issuer: *const [u8; 32],
    serial: *const u8,
    serial_length: usize,
    issuer_serial_hash: *const [u8; 32],
    timestamps: *const CRLiteTimestamp,
    timestamp_count: usize,
) -> CRLiteStatus {
    if filters.is_null() || issuer.is_null() || issuer_serial_hash.is_null() || (timestamps.is_null() && timestamp_count > 0) || (serial.is_null() && serial_length > 0) {
        return CRLiteStatus::NotCovered;
    }
    // SAFETY: The caller passes valid pointers and lengths.
    let (filters, serial, timestamps) = unsafe {
        (
            ak::slice_from_raw_parts(filters, filter_count),
            ak::slice_from_raw_parts(serial, serial_length),
            ak::slice_from_raw_parts(timestamps, timestamp_count),
        )
    };
    // SAFETY: Each filter pointer comes from crlite_filter_parse.
    let filters: Vec<&Filter> = filters.iter().filter(|filter| !filter.is_null()).map(|filter| unsafe { &**filter }).collect();
    let timestamps: Vec<([u8; 32], u64)> = timestamps.iter().map(|entry| (entry.log_id, entry.timestamp)).collect();
    // SAFETY: Both hashes point at 32 bytes.
    let (issuer, issuer_serial_hash) = unsafe { (&*issuer, &*issuer_serial_hash) };
    match check(&filters, issuer, serial, issuer_serial_hash, &timestamps) {
        Membership::Good => CRLiteStatus::Good,
        Membership::Revoked => CRLiteStatus::Revoked,
        Membership::NotEnrolled => CRLiteStatus::NotEnrolled,
        Membership::NotCovered => CRLiteStatus::NotCovered,
    }
}

/// The signed bytes of a Remote Settings changeset, or null if it is no valid changeset. Free them with
/// `crlite_bytes_free`.
///
/// # Safety
/// `json` must be valid for `length` bytes, and `out_length` must be writable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn crlite_signed_payload(json: *const u8, length: usize, out_length: *mut usize) -> *mut u8 {
    if json.is_null() || out_length.is_null() {
        return std::ptr::null_mut();
    }
    // SAFETY: The caller passes a valid buffer.
    let Some(payload) = signed_payload(unsafe { ak::slice_from_raw_parts(json, length) }) else {
        return std::ptr::null_mut();
    };
    let payload = payload.into_boxed_slice();
    // SAFETY: out_length is writable.
    unsafe { *out_length = payload.len() };
    Box::into_raw(payload).cast::<u8>()
}

/// # Safety
/// `bytes` and `length` must come from `crlite_signed_payload`.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn crlite_bytes_free(bytes: *mut u8, length: usize) {
    if !bytes.is_null() {
        // SAFETY: The bytes were a boxed slice of this length.
        drop(unsafe { Box::from_raw(std::ptr::slice_from_raw_parts_mut(bytes, length)) });
    }
}
