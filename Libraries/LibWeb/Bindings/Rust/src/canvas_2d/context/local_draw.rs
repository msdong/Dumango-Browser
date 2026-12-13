/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! drawImage() of an image at its own size onto pixels that the canvas knows, blended here and put as pixels, so that
//! the canvas still knows its pixels afterwards.
// OPTIMIZATION: Reading a canvas back after drawImage() otherwise waits for a round trip to the Compositor, 140 µs for
//               a small canvas instead of 5 µs. Pages that draw an image and then read the canvas, as image filters and
//               MotionMark "Images" do, wait for one on each canvas they draw on.

use core::ptr::NonNull;

use libcompositing_rust::display_list::canvas_2d_recorder::{AlphaType, ColorSpace};
use libgfx_rust::image_frame::ImageFrameHandle;
use libgfx_rust::{CompositingAndBlendingOperator, FloatRect, IntPoint, IntRect, IntSize};

use super::ContextState;
use crate::canvas_2d::pixel_frames::{PutPixels, put_pixels};
use crate::canvas_2d::premultiply::{premultiply, unpremultiply};

/// The most pixels a draw blends here: as many as a put record carries inline.
const MAXIMUM_PIXELS_DRAWN_HERE: i64 = 32 * 1024 / 4;

/// The most draws blended here between two reads of the canvas. A page that reads a canvas once and then draws many
/// images on it, as a game does, gets its draws recorded as they are, which costs less than blending them here.
const MAXIMUM_DRAWS_HERE_PER_READ: u32 = 4;

/// The integer the float is, if it is one that fits in an int.
fn integer(value: f32) -> Option<i32> {
    #[allow(clippy::cast_possible_truncation, reason = "the value is checked to be an integer in range first")]
    (value.fract() == 0.0 && value.abs() <= 1e9).then(|| value as i32)
}

/// The premultiplied RGBA pixel of a frame pixel, which is premultiplied BGRA or unpremultiplied RGBA.
#[inline(always)]
fn premultiplied_rgba_of_frame_pixel(pixel: &[u8], premultiplied_bgra: bool) -> [u8; 4] {
    if premultiplied_bgra {
        [pixel[2], pixel[1], pixel[0], pixel[3]]
    } else {
        premultiplied_rgba(pixel)
    }
}

#[inline(always)]
fn premultiplied_rgba(pixel: &[u8]) -> [u8; 4] {
    let alpha = pixel[3];
    [premultiply(pixel[0], alpha), premultiply(pixel[1], alpha), premultiply(pixel[2], alpha), alpha]
}

#[inline(always)]
fn unpremultiplied_rgba(pixel: [u8; 4]) -> [u8; 4] {
    let alpha = pixel[3];
    [unpremultiply(pixel[0], alpha), unpremultiply(pixel[1], alpha), unpremultiply(pixel[2], alpha), alpha]
}

/// Blends a row of frame pixels over a row of the unpremultiplied pixels a readback gives, or over transparent black,
/// into a row of unpremultiplied RGBA pixels.
fn blend_row(frame_row: &[u8], premultiplied_bgra: bool, below_row: Option<&[u8]>, out: &mut [u8]) {
    for (column, (source, out)) in frame_row.chunks_exact(4).zip(out.chunks_exact_mut(4)).enumerate() {
        let source_alpha = source[3];
        let below = below_row.map(|below_row| &below_row[column * 4..column * 4 + 4]);
        let result = match (source_alpha, below) {
            // NB: A readback is unpremultiplied from what the canvas holds, so premultiplying and unpremultiplying
            //     it again gives it back unchanged.
            (0, Some(below)) => [below[0], below[1], below[2], below[3]],
            (0, None) => [0; 4],
            (255, _) | (_, None) => unpremultiplied_rgba(premultiplied_rgba_of_frame_pixel(source, premultiplied_bgra)),
            (_, Some(below)) => unpremultiplied_rgba(source_over(
                premultiplied_rgba_of_frame_pixel(source, premultiplied_bgra),
                premultiplied_rgba(below),
            )),
        };
        out.copy_from_slice(&result);
    }
}

/// The premultiplied source pixel drawn over the premultiplied destination pixel with source-over, rounded to the
/// nearest. https://drafts.fxtf.org/compositing/#porterduffcompositingoperators_srcover
#[inline(always)]
pub(super) fn source_over(source: [u8; 4], destination: [u8; 4]) -> [u8; 4] {
    let remaining = 255 - u32::from(source[3]);
    let mut result = [0; 4];
    for channel in 0..4 {
        let below = (u32::from(destination[channel]) * remaining + 127) / 255;
        // NB: A premultiplied component is at most its alpha, so the sum is at most 255.
        #[allow(clippy::cast_possible_truncation, reason = "the sum is at most 255")]
        let sum = (u32::from(source[channel]) + below).min(255) as u8;
        result[channel] = sum;
    }
    result
}

impl ContextState {
    /// Draws the source rectangle of the frame on the destination rectangle by blending it here over the pixels that
    /// the canvas knows and putting the result, if that gives what drawing it in the Compositor would. That is so for a
    /// frame drawn at its own size at whole pixels with source-over and nothing else that changes it (no scaling, no
    /// transform other than a translation by whole pixels, no clip, shadow, filter or global alpha), onto pixels the
    /// canvas knows. Returns whether it drew.
    pub(crate) fn draw_image_frame_here(
        &self,
        frame: &ImageFrameHandle,
        source_rect: FloatRect,
        destination_rect: FloatRect,
    ) -> bool {
        let color_space = ColorSpace::Srgb;
        if !self.premultiplies_pixels_itself(color_space)
            || self.local_draws_since_read.get() >= MAXIMUM_DRAWS_HERE_PER_READ
            || !frame.color_space_is_srgb()
        {
            return false;
        }
        let premultiplied_bgra = frame.has_premultiplied_bgra8888_pixels();
        if !premultiplied_bgra && !frame.has_unpremultiplied_rgba8888_pixels() {
            return false;
        }

        let state = self.drawing_state();
        let [a, b, c, d, e, f] = state.transform.values;
        if a != 1.0
            || b != 0.0
            || c != 0.0
            || d != 1.0
            || state.global_alpha != 1.0
            || state.current_compositing_and_blending_operator != CompositingAndBlendingOperator::SourceOver
            || state.filter.is_some()
            || state.clipped
            || Self::compositing(&state).shadow.is_some()
        {
            return false;
        }
        drop(state);

        // The frame is drawn whole, at its own size, at whole pixels.
        let (frame_width, frame_height) = (frame.width(), frame.height());
        let whole_frame = FloatRect::new(0.0, 0.0, frame_width as f32, frame_height as f32);
        if source_rect != whole_frame
            || destination_rect.width != frame_width as f32
            || destination_rect.height != frame_height as f32
        {
            return false;
        }
        let (Some(x), Some(y), Some(e), Some(f)) = (
            integer(destination_rect.x),
            integer(destination_rect.y),
            integer(e),
            integer(f),
        ) else {
            return false;
        };
        let (left, top) = (i64::from(x) + i64::from(e), i64::from(y) + i64::from(f));

        // Only the pixels inside the canvas change.
        let size = self.size();
        let visible_left = left.max(0);
        let visible_top = top.max(0);
        let visible_right = (left + i64::from(frame_width)).min(i64::from(size.width));
        let visible_bottom = (top + i64::from(frame_height)).min(i64::from(size.height));
        if visible_left >= visible_right || visible_top >= visible_bottom {
            // NB: Nothing of the image lands on the canvas, so nothing changes.
            return true;
        }
        if (visible_right - visible_left) * (visible_bottom - visible_top) > MAXIMUM_PIXELS_DRAWN_HERE {
            return false;
        }
        #[allow(clippy::cast_possible_truncation, reason = "the visible rectangle is inside the canvas")]
        let visible = IntRect {
            x: visible_left as i32,
            y: visible_top as i32,
            width: (visible_right - visible_left) as i32,
            height: (visible_bottom - visible_top) as i32,
        };
        let (width, height) = (visible.width as usize, visible.height as usize);

        // The unpremultiplied pixels under the image, as reading them back would give them, or None for transparent
        // black.
        let below = if self.known_blank.get() {
            None
        } else {
            let readback = self.cached_readback.borrow();
            let Some(readback) = readback.as_ref() else {
                return false;
            };
            let outer = readback.rect;
            if readback.alpha_type != AlphaType::Unpremultiplied
                || readback.color_space != color_space
                || !readback.pixels.has_unpremultiplied_rgba8888_pixels()
                || readback.pixels.width() != outer.width
                || readback.pixels.height() != outer.height
                || visible.x < outer.x
                || visible.y < outer.y
                || visible.x + visible.width > outer.x + outer.width
                || visible.y + visible.height > outer.y + outer.height
            {
                return false;
            }
            Some((readback.pixels.clone(), (visible.x - outer.x) as usize, (visible.y - outer.y) as usize))
        };

        // NB: The canvas holds the premultiplied pixels that the readback unpremultiplied, and premultiplying them
        //     again gives exactly those. The blended pixels go back unpremultiplied to the put below, which
        //     premultiplies them again to exactly what was blended.
        let row_size = width * 4;
        let mut blended = vec![0u8; row_size * height];
        let frame_pitch = frame.pitch();
        let frame_column = (visible_left - left) as usize;
        let frame_first_row = (visible_top - top) as usize;
        for row in 0..height {
            // SAFETY: The row is inside the frame, whose pixels the handle keeps mapped and nothing changes.
            let frame_row = unsafe {
                core::slice::from_raw_parts(
                    frame.pixels().as_ptr().add((frame_first_row + row) * frame_pitch),
                    frame.minimum_pitch(),
                )
            };
            let below_row = below.as_ref().map(|(pixels, column, first_row)| {
                // SAFETY: The visible rectangle is inside the readback, as checked above, and nothing changes it.
                unsafe {
                    core::slice::from_raw_parts(
                        pixels.pixels().as_ptr().add((first_row + row) * pixels.pitch() + column * 4),
                        row_size,
                    )
                }
            });
            let out = &mut blended[row * row_size..(row + 1) * row_size];
            blend_row(&frame_row[frame_column * 4..(frame_column + width) * 4], premultiplied_bgra, below_row, out);
        }
        drop(below);

        let position = IntPoint {
            x: visible.x,
            y: visible.y,
        };
        let put_size = IntSize {
            width: visible.width,
            height: visible.height,
        };
        // SAFETY: The blended pixels are `height` rows of `row_size` bytes, which nothing else touches.
        let put = unsafe {
            put_pixels(
                NonNull::new_unchecked(blended.as_mut_ptr()),
                row_size,
                visible.width,
                visible.height,
                color_space,
                |pixels| self.record(|recorder| recorder.put_pixels(pixels, position, put_size)),
            )
        };
        let readback = match put {
            Some(PutPixels::Inline(readback)) => readback,
            Some(PutPixels::Frame(frame, readback)) => {
                self.record(|recorder| recorder.put_image_frame(&frame, position));
                readback
            }
            // NB: Out of memory, the draw is recorded as it is instead.
            None => return false,
        };
        self.did_draw();
        if let Some(readback) = readback {
            self.keep_put_readback(readback, visible, color_space);
        }
        self.local_draws_since_read.set(self.local_draws_since_read.get() + 1);
        true
    }
}

#[cfg(test)]
mod tests {
    use super::source_over;
    use crate::canvas_2d::premultiply::{premultiply, unpremultiply};

    #[test]
    fn premultiplying_a_readback_gives_back_the_premultiplied_pixel() {
        for alpha in 0..=255u8 {
            for component in 0..=alpha {
                assert_eq!(premultiply(unpremultiply(component, alpha), alpha), component, "{component} at {alpha}");
            }
        }
    }

    #[test]
    fn source_over_blends_with_rounding() {
        assert_eq!(source_over([10, 20, 30, 255], [200, 100, 50, 255]), [10, 20, 30, 255]);
        assert_eq!(source_over([0, 0, 0, 0], [200, 100, 50, 255]), [200, 100, 50, 255]);
        assert_eq!(source_over([64, 0, 0, 128], [0, 0, 255, 255]), [64, 0, 127, 255]);
        assert_eq!(source_over([64, 0, 0, 128], [0, 0, 0, 0]), [64, 0, 0, 128]);
    }
}
