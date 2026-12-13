/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! The conversions of premultiply_sse2.rs for eight pixels at a time with AVX2, for processors that have it. Each
//! 128-bit half of a register does what the SSE2 conversion does with four pixels, so the results are the same.

use core::arch::x86_64::*;

/// Premultiplies four RGBA pixels held as sixteen 16-bit lanes, two in each half; the alpha lanes keep their alpha.
/// Also returns each pixel's alpha in all four of its lanes.
#[inline]
#[target_feature(enable = "avx2")]
fn premultiply_two(pixels: __m256i, alpha_lanes: __m256i) -> (__m256i, __m256i) {
    let alpha = _mm256_shufflehi_epi16::<0xff>(_mm256_shufflelo_epi16::<0xff>(pixels));
    let rounded = _mm256_add_epi16(_mm256_mullo_epi16(pixels, alpha), _mm256_set1_epi16(128));
    let premultiplied = _mm256_srli_epi16::<8>(_mm256_add_epi16(rounded, _mm256_srli_epi16::<8>(rounded)));
    let premultiplied = _mm256_or_si256(_mm256_andnot_si256(alpha_lanes, premultiplied), _mm256_and_si256(alpha_lanes, pixels));
    (premultiplied, alpha)
}

/// Unpremultiplies four premultiplied RGBA pixels held as sixteen 16-bit lanes, two in each half, with each pixel's alpha in all its lanes
/// and the reciprocal of each pixel's alpha (of 1 for a transparent pixel) in all lanes of its half of `low_reciprocal`
/// or `high_reciprocal`.
#[inline]
#[target_feature(enable = "avx2")]
fn unpremultiply_two(premultiplied: __m256i, alpha: __m256i, low_reciprocal: __m256, high_reciprocal: __m256, alpha_lanes: __m256i) -> __m256i {
    let zero = _mm256_setzero_si256();
    // NB: At most 255 × 255 + 127, which fits in 16 bits. A transparent pixel is premultiplied to all zeros.
    let numerator = _mm256_add_epi16(_mm256_mullo_epi16(premultiplied, _mm256_set1_epi16(255)), _mm256_srli_epi16::<1>(alpha));
    // NB: The product with the rounded reciprocal lies within 3 × 10⁻⁵ of the exact quotient n / a, and a quotient
    //     that is not whole lies at least 1 / 255 below the next integer, so adding 10⁻³ before truncating gives
    //     the truncated exact quotient in every case.
    let quotient = |numerator: __m256i, reciprocal: __m256| {
        let quotient = _mm256_add_ps(_mm256_mul_ps(_mm256_cvtepi32_ps(numerator), reciprocal), _mm256_set1_ps(1.0e-3));
        _mm256_cvttps_epi32(_mm256_min_ps(quotient, _mm256_set1_ps(255.0)))
    };
    let low = quotient(_mm256_unpacklo_epi16(numerator, zero), low_reciprocal);
    let high = quotient(_mm256_unpackhi_epi16(numerator, zero), high_reciprocal);
    let components = _mm256_packs_epi32(low, high);
    _mm256_or_si256(_mm256_andnot_si256(alpha_lanes, components), _mm256_and_si256(alpha_lanes, premultiplied))
}

/// Converts the whole groups of eight pixels at the start of `source` as premultiply_rgba_into_bgra_and_round_trip()
/// does, and returns how many bytes it converted.
#[target_feature(enable = "avx2")]
pub(super) fn premultiply_rgba_into_bgra_and_round_trip(source: &[u8], premultiplied: &mut [u8], round_trip: &mut [u8]) -> usize {
    assert!(source.len() == premultiplied.len() && source.len() == round_trip.len());
    let size = source.len() / 32 * 32;
    // SAFETY: The caller runs only where the processor has AVX2, and each group of 32 bytes lies inside all three slices, which are equally long.
    unsafe {
        let zero = _mm256_setzero_si256();
        let alpha_lanes = _mm256_set_epi16(-1, 0, 0, 0, -1, 0, 0, 0, -1, 0, 0, 0, -1, 0, 0, 0);
        let alpha_bytes = _mm256_set1_epi32(0xff00_0000u32 as i32);
        // NB: RGBA becomes BGRA: bytes 0, 1, 2, 3 of each pixel take bytes 2, 1, 0, 3.
        let bgra = |pixels: __m256i| _mm256_shufflehi_epi16::<0xc6>(_mm256_shufflelo_epi16::<0xc6>(pixels));
        for offset in (0..size).step_by(32) {
            let pixels = _mm256_loadu_si256(source.as_ptr().add(offset).cast());
            // OPTIMIZATION: Opaque pixels stay as they are, only in another order.
            if _mm256_movemask_epi8(_mm256_cmpeq_epi32(_mm256_and_si256(pixels, alpha_bytes), alpha_bytes)) == -1 {
                _mm256_storeu_si256(round_trip.as_mut_ptr().add(offset).cast(), pixels);
                let swapped = _mm256_packus_epi16(bgra(_mm256_unpacklo_epi8(pixels, zero)), bgra(_mm256_unpackhi_epi8(pixels, zero)));
                _mm256_storeu_si256(premultiplied.as_mut_ptr().add(offset).cast(), swapped);
                continue;
            }
            // OPTIMIZATION: Transparent pixels become transparent black, as the transparent parts of an image are.
            if _mm256_testz_si256(pixels, alpha_bytes) == 1 {
                _mm256_storeu_si256(round_trip.as_mut_ptr().add(offset).cast(), zero);
                _mm256_storeu_si256(premultiplied.as_mut_ptr().add(offset).cast(), zero);
                continue;
            }
            let (low, low_alpha) = premultiply_two(_mm256_unpacklo_epi8(pixels, zero), alpha_lanes);
            let (high, high_alpha) = premultiply_two(_mm256_unpackhi_epi8(pixels, zero), alpha_lanes);
            // NB: One division gives the reciprocals of the alphas of all eight pixels.
            let alphas = _mm256_cvtepi32_ps(_mm256_max_epi16(_mm256_srli_epi32::<24>(pixels), _mm256_set1_epi32(1)));
            let reciprocals = _mm256_div_ps(_mm256_set1_ps(1.0), alphas);
            let back = _mm256_packus_epi16(
                unpremultiply_two(
                    low,
                    low_alpha,
                    _mm256_shuffle_ps::<0x00>(reciprocals, reciprocals),
                    _mm256_shuffle_ps::<0x55>(reciprocals, reciprocals),
                    alpha_lanes,
                ),
                unpremultiply_two(
                    high,
                    high_alpha,
                    _mm256_shuffle_ps::<0xaa>(reciprocals, reciprocals),
                    _mm256_shuffle_ps::<0xff>(reciprocals, reciprocals),
                    alpha_lanes,
                ),
            );
            _mm256_storeu_si256(round_trip.as_mut_ptr().add(offset).cast(), back);
            _mm256_storeu_si256(premultiplied.as_mut_ptr().add(offset).cast(), _mm256_packus_epi16(bgra(low), bgra(high)));
        }
    }
    size
}
