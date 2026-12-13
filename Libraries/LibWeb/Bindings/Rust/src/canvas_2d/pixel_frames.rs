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

use super::canvas::{local_image_frame_from_pixels, premultiplied_image_frame_from_pixels};
use super::premultiply::{premultiply_rgba_into_bgra_and_round_trip, unpremultiply_bgra_into_rgba};

/// The most bytes of pixels that a canvas keeps as what it reads back after putImageData().
const MAXIMUM_BYTES_OF_PUT_READBACK: usize = 16 * 1024 * 1024;

fn row_size_and_height(width: i32, height: i32) -> Option<(usize, usize)> {
    let width = usize::try_from(width).ok().filter(|width| *width > 0)?;
    let height = usize::try_from(height).ok().filter(|height| *height > 0)?;
    Some((width.checked_mul(4)?, height))
}

/// The most bytes of pixels that a putImageData() record carries itself, instead of sharing memory for them.
const MAXIMUM_BYTES_OF_PUT_RECORD: usize = 32 * 1024;

/// What putImageData() sets, besides the unpremultiplied pixels that the canvas reads back from it, if they are not
/// too many to keep.
pub(crate) enum PutPixels {
    /// Few enough pixels for the record to carry, which the caller was given to record.
    Inline(Option<ImageFrameHandle>),
    /// The premultiplied BGRA8888 frame.
    Frame(ImageFrameHandle, Option<ImageFrameHandle>),
}

thread_local! {
    // OPTIMIZATION: Buffers for pixels that a record carries, reused from one putImageData() to the next instead of
    //               allocated and zeroed for each.
    static INLINE_BUFFERS: core::cell::RefCell<(Vec<u8>, Vec<u8>)> = const { core::cell::RefCell::new((Vec::new(), Vec::new())) };
}

/// Premultiplies unpremultiplied RGBA8888 rows for putImageData(). Gives `record_inline` the premultiplied BGRA8888
/// pixels, in rows of 4 × width bytes, if they are few enough for a record to carry.
///
/// # Safety
///
/// The rows must be readable, and no script may change them during the call.
pub(crate) unsafe fn put_pixels(
    first_row: NonNull<u8>,
    pitch: usize,
    width: i32,
    height: i32,
    color_space: ColorSpace,
    record_inline: impl FnOnce(&[u8]),
) -> Option<PutPixels> {
    let (row_size, rows) = row_size_and_height(width, height)?;
    let size = row_size.checked_mul(rows)?;
    if size <= MAXIMUM_BYTES_OF_PUT_RECORD
        && let Some(put) = INLINE_BUFFERS.with(|buffers| {
            let mut buffers = buffers.try_borrow_mut().ok()?;
            let (premultiplied, round_trip) = &mut *buffers;
            premultiplied.resize(MAXIMUM_BYTES_OF_PUT_RECORD, 0);
            round_trip.resize(MAXIMUM_BYTES_OF_PUT_RECORD, 0);
            // SAFETY: The caller vouches for the rows, and the buffers hold `size` bytes.
            unsafe { convert_rows(first_row, pitch, row_size, rows, &mut premultiplied[..size], &mut round_trip[..size]) };
            // SAFETY: The buffer holds `rows` rows of `row_size` bytes.
            let readback = unsafe {
                local_image_frame_from_pixels(NonNull::new_unchecked(round_trip.as_mut_ptr()), row_size, width, height, color_space)
            };
            record_inline(&premultiplied[..size]);
            Some(PutPixels::Inline(readback))
        })
    {
        return Some(put);
    }
    let keeps_readback = size <= MAXIMUM_BYTES_OF_PUT_READBACK;
    let mut premultiplied = zeroed_buffer(size)?;
    let mut round_trip = if keeps_readback { zeroed_buffer(size)? } else { Vec::new() };
    if keeps_readback {
        // SAFETY: The caller vouches for the rows, and both buffers hold `size` bytes.
        unsafe { convert_rows(first_row, pitch, row_size, rows, &mut premultiplied, &mut round_trip) };
    } else {
        let mut scratch = vec![0; row_size];
        for y in 0..rows {
            // SAFETY: The caller vouches for the row.
            unsafe {
                convert_rows(
                    first_row.add(y * pitch),
                    pitch,
                    row_size,
                    1,
                    &mut premultiplied[y * row_size..(y + 1) * row_size],
                    &mut scratch,
                )
            };
        }
    }
    let readback = if keeps_readback {
        // SAFETY: The buffer holds `rows` rows of `row_size` bytes.
        unsafe {
            local_image_frame_from_pixels(NonNull::new_unchecked(round_trip.as_mut_ptr()), row_size, width, height, color_space)
        }
    } else {
        None
    };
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
    Some(PutPixels::Frame(frame, readback))
}

/// Converts `rows` rows of `row_size` bytes, `pitch` bytes apart, into the packed rows of both buffers.
///
/// # Safety
///
/// The rows must be readable.
unsafe fn convert_rows(
    first_row: NonNull<u8>,
    pitch: usize,
    row_size: usize,
    rows: usize,
    premultiplied: &mut [u8],
    round_trip: &mut [u8],
) {
    // OPTIMIZATION: Rows without gaps between them convert at once, so that the vector code also converts the last
    //               pixels of each row, which do not fill a vector, instead of converting them one by one.
    if pitch == row_size {
        // SAFETY: The caller vouches for `rows` readable rows of `row_size` bytes, which follow each other.
        let source = unsafe { core::slice::from_raw_parts(first_row.as_ptr(), row_size * rows) };
        premultiply_rgba_into_bgra_and_round_trip(source, premultiplied, round_trip);
        return;
    }
    for y in 0..rows {
        // SAFETY: The caller vouches for `rows` readable rows of `row_size` bytes, `pitch` bytes apart.
        let source = unsafe { core::slice::from_raw_parts(first_row.as_ptr().add(y * pitch), row_size) };
        let range = y * row_size..(y + 1) * row_size;
        premultiply_rgba_into_bgra_and_round_trip(source, &mut premultiplied[range.clone()], &mut round_trip[range]);
    }
}

fn zeroed_buffer(size: usize) -> Option<Vec<u8>> {
    let mut buffer = Vec::new();
    buffer.try_reserve_exact(size).ok()?;
    buffer.resize(size, 0);
    Some(buffer)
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
    let mut pixels = zeroed_buffer(row_size.checked_mul(rows)?)?;
    for (y, destination) in pixels.chunks_exact_mut(row_size).enumerate() {
        // SAFETY: The handle keeps `rows` rows of `pitch` bytes mapped, which nothing changes once it is made.
        let source =
            unsafe { core::slice::from_raw_parts(readback.pixels().as_ptr().add(y * readback.pitch()), row_size) };
        unpremultiply_bgra_into_rgba(source, destination);
    }
    // SAFETY: The buffer holds `rows` rows of `row_size` bytes.
    unsafe {
        local_image_frame_from_pixels(
            NonNull::new_unchecked(pixels.as_mut_ptr()),
            row_size,
            readback.width(),
            readback.height(),
            color_space,
        )
    }
}
