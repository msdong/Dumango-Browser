/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! The fingerprinting protection's noise for pixels a page reads back, which LibWeb/Fingerprinting/Farbling.cpp makes.

use std::borrow::Cow;

unsafe extern "C" {
    fn web_fingerprinting_seed_for_current_realm() -> u64;
    fn web_fingerprinting_seed_for_realm(realm: *mut core::ffi::c_void) -> u64;
    fn web_fingerprinting_is_enabled() -> bool;
    fn web_fingerprinting_farble_pixels(pixels: *mut u8, width: usize, height: usize, pitch: usize, seed: u64);
}

/// Whether the fingerprinting protection is on.
pub(crate) fn is_enabled() -> bool {
    // SAFETY: The function only reads a flag.
    unsafe { web_fingerprinting_is_enabled() }
}

/// The noise of the current realm's site, if the protection is on.
pub(crate) fn seed_for_current_realm() -> Option<u64> {
    // SAFETY: The function only reads the current realm's settings.
    let seed = unsafe { web_fingerprinting_seed_for_current_realm() };
    (seed != 0).then_some(seed)
}

/// Adds the noise to RGBA pixels with 8 bits per channel, rows `pitch` bytes apart.
///
/// # Safety
/// `pixels` points to `height` rows of `pitch` bytes, each with room for `width` pixels of 4 bytes.
pub(crate) unsafe fn farble_pixels(pixels: *mut u8, width: usize, height: usize, pitch: usize, seed: u64) {
    // SAFETY: The caller vouches for the pixels.
    unsafe { web_fingerprinting_farble_pixels(pixels, width, height, pitch, seed) }
}

/// The pixels of a readback of RGBA bytes with the noise added, if the protection is on.
pub(crate) fn farbled_rgba_readback(pixels: &[u8], width: i32, height: i32) -> Cow<'_, [u8]> {
    let (Some(seed), Ok(width), Ok(height)) = (seed_for_current_realm(), usize::try_from(width), usize::try_from(height)) else {
        return Cow::Borrowed(pixels);
    };
    let pitch = width * 4;
    if width == 0 || height == 0 || pixels.len() < pitch * height {
        return Cow::Borrowed(pixels);
    }
    let mut farbled = pixels.to_vec();
    // SAFETY: The copy holds height rows of width pixels, as checked above.
    unsafe { farble_pixels(farbled.as_mut_ptr(), width, height, pitch, seed) };
    Cow::Owned(farbled)
}

/// The noise of a realm's site, if the protection is on.
pub(crate) fn seed_for_realm(realm: libjs_rust::api::Gc<libjs_rust::api::Realm>) -> Option<u64> {
    // SAFETY: The realm is live while the call reads its settings.
    let seed = unsafe { web_fingerprinting_seed_for_realm(realm.as_ptr().cast()) };
    (seed != 0).then_some(seed)
}

/// Scales the samples an offline audio context rendered by a factor just below one that differs from site to site, so
/// that the sum of the samples, which identifies a device's audio stack, differs between sites as well, far below what
/// anyone can hear.
pub(crate) fn farble_audio_samples(samples: &mut [f32], seed: u64) {
    let factor = 1.0 - ((seed % 997) + 1) as f64 * 1e-7;
    for sample in samples {
        *sample = (*sample as f64 * factor) as f32;
    }
}
