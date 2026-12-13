/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! The conversions of premultiply.rs for four pixels at a time with SSE2, which every x86-64 processor has. They give
//! exactly what the scalar conversions give: premultiplication rounds x / 255 to the nearest as (t + (t >> 8)) >> 8
//! with t = x + 128, and unpremultiplication multiplies by the reciprocal of the alpha in floats, close enough to the
//! exact quotient to truncate to the same integer (see unpremultiply_two()).

use core::arch::x86_64::*;

/// Premultiplies two RGBA pixels held as eight 16-bit lanes; the alpha lanes keep their alpha. Also returns each
/// pixel's alpha in all four of its lanes.
#[inline(always)]
fn premultiply_two(pixels: __m128i, alpha_lanes: __m128i) -> (__m128i, __m128i) {
    // SAFETY: SSE2 is part of x86-64.
    unsafe {
        let alpha = _mm_shufflehi_epi16::<0xff>(_mm_shufflelo_epi16::<0xff>(pixels));
        let rounded = _mm_add_epi16(_mm_mullo_epi16(pixels, alpha), _mm_set1_epi16(128));
        let premultiplied = _mm_srli_epi16::<8>(_mm_add_epi16(rounded, _mm_srli_epi16::<8>(rounded)));
        let premultiplied = _mm_or_si128(_mm_andnot_si128(alpha_lanes, premultiplied), _mm_and_si128(alpha_lanes, pixels));
        (premultiplied, alpha)
    }
}

/// Unpremultiplies two premultiplied RGBA pixels held as eight 16-bit lanes, with each pixel's alpha in all its lanes
/// and the reciprocal of each pixel's alpha (of 1 for a transparent pixel) in all lanes of `low_reciprocal` and
/// `high_reciprocal`.
#[inline(always)]
fn unpremultiply_two(premultiplied: __m128i, alpha: __m128i, low_reciprocal: __m128, high_reciprocal: __m128, alpha_lanes: __m128i) -> __m128i {
    // SAFETY: SSE2 is part of x86-64.
    unsafe {
        let zero = _mm_setzero_si128();
        // NB: At most 255 × 255 + 127, which fits in 16 bits. A transparent pixel is premultiplied to all zeros.
        let numerator = _mm_add_epi16(_mm_mullo_epi16(premultiplied, _mm_set1_epi16(255)), _mm_srli_epi16::<1>(alpha));
        // NB: The product with the rounded reciprocal lies within 3 × 10⁻⁵ of the exact quotient n / a, and a quotient
        //     that is not whole lies at least 1 / 255 below the next integer, so adding 10⁻³ before truncating gives
        //     the truncated exact quotient in every case.
        let quotient = |numerator: __m128i, reciprocal: __m128| {
            let quotient = _mm_add_ps(_mm_mul_ps(_mm_cvtepi32_ps(numerator), reciprocal), _mm_set1_ps(1.0e-3));
            _mm_cvttps_epi32(_mm_min_ps(quotient, _mm_set1_ps(255.0)))
        };
        let low = quotient(_mm_unpacklo_epi16(numerator, zero), low_reciprocal);
        let high = quotient(_mm_unpackhi_epi16(numerator, zero), high_reciprocal);
        let components = _mm_packs_epi32(low, high);
        _mm_or_si128(_mm_andnot_si128(alpha_lanes, components), _mm_and_si128(alpha_lanes, premultiplied))
    }
}

/// Converts the whole groups of four pixels at the start of `source` as premultiply_rgba_into_bgra_and_round_trip()
/// does, and returns how many bytes it converted.
pub(super) fn premultiply_rgba_into_bgra_and_round_trip(source: &[u8], premultiplied: &mut [u8], round_trip: &mut [u8]) -> usize {
    assert!(source.len() == premultiplied.len() && source.len() == round_trip.len());
    let size = source.len() / 16 * 16;
    // SAFETY: SSE2 is part of x86-64, and each group of 16 bytes lies inside all three slices, which are equally long.
    unsafe {
        let zero = _mm_setzero_si128();
        let alpha_lanes = _mm_set_epi16(-1, 0, 0, 0, -1, 0, 0, 0);
        let alpha_bytes = _mm_set1_epi32(0xff00_0000u32 as i32);
        // NB: RGBA becomes BGRA: bytes 0, 1, 2, 3 of each pixel take bytes 2, 1, 0, 3.
        let bgra = |pixels: __m128i| _mm_shufflehi_epi16::<0xc6>(_mm_shufflelo_epi16::<0xc6>(pixels));
        for offset in (0..size).step_by(16) {
            let pixels = _mm_loadu_si128(source.as_ptr().add(offset).cast());
            // OPTIMIZATION: Opaque pixels stay as they are, only in another order.
            if _mm_movemask_epi8(_mm_cmpeq_epi32(_mm_and_si128(pixels, alpha_bytes), alpha_bytes)) == 0xffff {
                _mm_storeu_si128(round_trip.as_mut_ptr().add(offset).cast(), pixels);
                let swapped = _mm_packus_epi16(bgra(_mm_unpacklo_epi8(pixels, zero)), bgra(_mm_unpackhi_epi8(pixels, zero)));
                _mm_storeu_si128(premultiplied.as_mut_ptr().add(offset).cast(), swapped);
                continue;
            }
            // OPTIMIZATION: Transparent pixels become transparent black, as the transparent parts of an image are.
            if _mm_movemask_epi8(_mm_cmpeq_epi32(_mm_and_si128(pixels, alpha_bytes), zero)) == 0xffff {
                _mm_storeu_si128(round_trip.as_mut_ptr().add(offset).cast(), zero);
                _mm_storeu_si128(premultiplied.as_mut_ptr().add(offset).cast(), zero);
                continue;
            }
            let (low, low_alpha) = premultiply_two(_mm_unpacklo_epi8(pixels, zero), alpha_lanes);
            let (high, high_alpha) = premultiply_two(_mm_unpackhi_epi8(pixels, zero), alpha_lanes);
            // NB: One division gives the reciprocals of the alphas of all four pixels.
            let alphas = _mm_cvtepi32_ps(_mm_max_epi16(_mm_srli_epi32::<24>(pixels), _mm_set1_epi32(1)));
            let reciprocals = _mm_div_ps(_mm_set1_ps(1.0), alphas);
            let back = _mm_packus_epi16(
                unpremultiply_two(
                    low,
                    low_alpha,
                    _mm_shuffle_ps::<0x00>(reciprocals, reciprocals),
                    _mm_shuffle_ps::<0x55>(reciprocals, reciprocals),
                    alpha_lanes,
                ),
                unpremultiply_two(
                    high,
                    high_alpha,
                    _mm_shuffle_ps::<0xaa>(reciprocals, reciprocals),
                    _mm_shuffle_ps::<0xff>(reciprocals, reciprocals),
                    alpha_lanes,
                ),
            );
            _mm_storeu_si128(round_trip.as_mut_ptr().add(offset).cast(), back);
            _mm_storeu_si128(premultiplied.as_mut_ptr().add(offset).cast(), _mm_packus_epi16(bgra(low), bgra(high)));
        }
    }
    size
}
