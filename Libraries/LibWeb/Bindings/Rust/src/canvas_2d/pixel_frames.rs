/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Frames of the pixels that putImageData() sets and getImageData() reads, premultiplied and unpremultiplied in
//! WebContent (see premultiply.rs), so that the Compositor only copies them.

use core::ptr::NonNull;

use libcompositing_rust::display_list::canvas_2d_recorder::ColorSpace;
use libgfx_rust::image_frame::ImageFrameHandle;

use super::canvas::{image_frame_from_pixels, premultiplied_image_frame_from_pixels};
use super::premultiply::{premultiply_rgba_into_bgra, round_trip_rgba, unpremultiply_bgra_into_rgba};

/// The most bytes of pixels that a canvas keeps as what it reads back after putImageData().
const MAXIMUM_BYTES_OF_PUT_READBACK: usize = 16 * 1024 * 1024;

/// Copies `height` rows of `row_size` bytes, `pitch` bytes apart, converting each with `convert`.
///
/// # Safety
///
/// The rows must be readable, and nothing may change them during the call.
unsafe fn converted_rows(
    first_row: NonNull<u8>,
    pitch: usize,
    row_size: usize,
    height: usize,
    convert: impl Fn(&[u8], &mut [u8]),
) -> Option<Vec<u8>> {
    let size = row_size.checked_mul(height)?;
    let mut pixels = Vec::new();
    pixels.try_reserve_exact(size).ok()?;
    pixels.resize(size, 0);
    for (y, destination) in pixels.chunks_exact_mut(row_size).enumerate() {
        // SAFETY: The caller vouches for `height` readable rows of `row_size` bytes, `pitch` bytes apart.
        let source = unsafe { core::slice::from_raw_parts(first_row.as_ptr().add(y * pitch), row_size) };
        convert(source, destination);
    }
    Some(pixels)
}

fn row_size_and_height(width: i32, height: i32) -> Option<(usize, usize)> {
    let width = usize::try_from(width).ok().filter(|width| *width > 0)?;
    let height = usize::try_from(height).ok().filter(|height| *height > 0)?;
    Some((width.checked_mul(4)?, height))
}

/// The premultiplied BGRA8888 frame for putImageData() to set of unpremultiplied RGBA8888 rows, and the unpremultiplied
/// pixels that the canvas reads back from it, if they are not too many to keep.
///
/// # Safety
///
/// The rows must be readable, and no script may change them during the call.
pub(crate) unsafe fn put_frames(
    first_row: NonNull<u8>,
    pitch: usize,
    width: i32,
    height: i32,
    color_space: ColorSpace,
) -> Option<(ImageFrameHandle, Option<ImageFrameHandle>)> {
    let (row_size, rows) = row_size_and_height(width, height)?;
    // SAFETY: The caller passes readable rows.
    let mut premultiplied = unsafe { converted_rows(first_row, pitch, row_size, rows, premultiply_rgba_into_bgra) }?;
    // SAFETY: The buffer holds `rows` rows of `row_size` bytes, which nothing changes during the call.
    let frame = unsafe {
        premultiplied_image_frame_from_pixels(
            NonNull::new_unchecked(premultiplied.as_mut_ptr()),
            row_size,
            width,
            height,
            color_space,
        )
    }?;
    if premultiplied.len() > MAXIMUM_BYTES_OF_PUT_READBACK {
        return Some((frame, None));
    }
    // SAFETY: The caller passes readable rows.
    let readback = unsafe {
        converted_rows(first_row, pitch, row_size, rows, |source, destination| {
            destination.copy_from_slice(source);
            round_trip_rgba(destination);
        })
    }
    .and_then(|mut pixels| {
        // SAFETY: The buffer holds `rows` rows of `row_size` bytes.
        unsafe {
            image_frame_from_pixels(NonNull::new_unchecked(pixels.as_mut_ptr()), row_size, width, height, color_space)
        }
    });
    Some((frame, readback))
}

/// The unpremultiplied RGBA8888 frame of a premultiplied BGRA8888 readback.
pub(crate) fn unpremultiplied_frame(readback: &ImageFrameHandle, color_space: ColorSpace) -> Option<ImageFrameHandle> {
    if !readback.has_premultiplied_bgra8888_pixels() {
        return None;
    }
    let (row_size, rows) = row_size_and_height(readback.width(), readback.height())?;
    if readback.pitch() < row_size {
        return None;
    }
    // SAFETY: The handle keeps `height` rows of `pitch` bytes mapped, which nothing changes once it is made.
    let mut pixels = unsafe {
        converted_rows(readback.pixels(), readback.pitch(), row_size, rows, unpremultiply_bgra_into_rgba)
    }?;
    // SAFETY: The buffer holds `rows` rows of `row_size` bytes.
    unsafe {
        image_frame_from_pixels(
            NonNull::new_unchecked(pixels.as_mut_ptr()),
            row_size,
            readback.width(),
            readback.height(),
            color_space,
        )
    }
}
