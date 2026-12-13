/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Premultiplication of the 8-bit pixels that putImageData() sets and getImageData() reads, done here instead of in the
//! Compositor. The canvas holds premultiplied pixels, which travel to and from the Compositor unchanged, so a canvas
//! reads back exactly the pixels that these functions say it holds, wherever the Compositor draws it.
//! https://html.spec.whatwg.org/multipage/canvas.html#premultiplied-alpha-and-the-2d-rendering-context
// OPTIMIZATION: A page that animates a canvas by reading its pixels, changing them and putting them back gets them back
//               from what it put, without waiting for a round trip to the Compositor in each getImageData().

/// A color component times the alpha, both out of 255, rounded to the nearest.
fn premultiply(component: u8, alpha: u8) -> u8 {
    let product = u32::from(component) * u32::from(alpha) + 127;
    // NB: The product is at most 255 × 255 + 127, so the quotient fits in a byte.
    #[allow(clippy::cast_possible_truncation, reason = "the quotient is at most 255")]
    let quotient = (product / 255) as u8;
    quotient
}

/// A premultiplied component divided by the alpha, rounded to the nearest and clamped to 255, for each alpha (the row)
/// and component (the column). A transparent pixel has no color, so it is transparent black.
static UNPREMULTIPLIED: [u8; 256 * 256] = {
    let mut table = [0; 256 * 256];
    let mut alpha = 1;
    while alpha < 256 {
        let mut component = 0;
        while component < 256 {
            let quotient = (component * 255 + alpha / 2) / alpha;
            #[allow(clippy::cast_possible_truncation, reason = "the quotient is clamped to 255")]
            let quotient = (if quotient > 255 { 255 } else { quotient }) as u8;
            table[alpha * 256 + component] = quotient;
            component += 1;
        }
        alpha += 1;
    }
    table
};

fn unpremultiply(component: u8, alpha: u8) -> u8 {
    UNPREMULTIPLIED[usize::from(alpha) * 256 + usize::from(component)]
}

/// Converts unpremultiplied RGBA8888 pixels to premultiplied BGRA8888 pixels.
pub(crate) fn premultiply_rgba_into_bgra(source: &[u8], destination: &mut [u8]) {
    assert_eq!(source.len(), destination.len());
    for (from, to) in source.chunks_exact(4).zip(destination.chunks_exact_mut(4)) {
        let alpha = from[3];
        to[0] = premultiply(from[2], alpha);
        to[1] = premultiply(from[1], alpha);
        to[2] = premultiply(from[0], alpha);
        to[3] = alpha;
    }
}

/// Converts premultiplied BGRA8888 pixels to unpremultiplied RGBA8888 pixels.
pub(crate) fn unpremultiply_bgra_into_rgba(source: &[u8], destination: &mut [u8]) {
    assert_eq!(source.len(), destination.len());
    for (from, to) in source.chunks_exact(4).zip(destination.chunks_exact_mut(4)) {
        let alpha = from[3];
        to[0] = unpremultiply(from[2], alpha);
        to[1] = unpremultiply(from[1], alpha);
        to[2] = unpremultiply(from[0], alpha);
        to[3] = alpha;
    }
}

/// Converts unpremultiplied RGBA8888 pixels in place to what a canvas that was given them reads back: premultiplied
/// and unpremultiplied again.
pub(crate) fn round_trip_rgba(pixels: &mut [u8]) {
    for pixel in pixels.chunks_exact_mut(4) {
        let alpha = pixel[3];
        for component in &mut pixel[..3] {
            *component = unpremultiply(premultiply(*component, alpha), alpha);
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn opaque_and_transparent_pixels() {
        let source = [10, 20, 30, 255, 40, 50, 60, 0];
        let mut premultiplied = [0; 8];
        premultiply_rgba_into_bgra(&source, &mut premultiplied);
        assert_eq!(premultiplied, [30, 20, 10, 255, 0, 0, 0, 0]);
        let mut back = [0; 8];
        unpremultiply_bgra_into_rgba(&premultiplied, &mut back);
        assert_eq!(back, [10, 20, 30, 255, 0, 0, 0, 0]);
        let mut round_trip = source;
        round_trip_rgba(&mut round_trip);
        assert_eq!(round_trip, back);
    }

    #[test]
    fn round_trip_agrees_with_both_conversions_for_every_value() {
        for alpha in 0..=255u8 {
            for component in 0..=255u8 {
                let source = [component, component, component, alpha];
                let mut premultiplied = [0; 4];
                premultiply_rgba_into_bgra(&source, &mut premultiplied);
                assert!(premultiplied[0] <= alpha);
                let mut back = [0; 4];
                unpremultiply_bgra_into_rgba(&premultiplied, &mut back);
                let mut round_trip = source;
                round_trip_rgba(&mut round_trip);
                assert_eq!(round_trip, back);
                if alpha == 255 {
                    assert_eq!(back, source);
                }
                // Reading back what was read back changes nothing.
                let mut again = back;
                round_trip_rgba(&mut again);
                assert_eq!(again, back);
            }
        }
    }

    #[test]
    fn translucent_pixels_lose_no_more_than_premultiplication_must() {
        let mut pixels = [200, 100, 7, 128, 255, 255, 255, 1];
        round_trip_rgba(&mut pixels);
        assert_eq!(&pixels[..4], &[199, 100, 8, 128]);
        assert_eq!(&pixels[4..], &[255, 255, 255, 1]);
    }
}
