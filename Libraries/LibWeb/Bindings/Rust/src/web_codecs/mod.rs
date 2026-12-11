/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! WebCodecs, https://w3c.github.io/webcodecs/

pub(crate) mod audio_data;
pub(crate) mod audio_decoder;
pub(crate) mod audio_encoder;
mod byte_codec;
mod decoder;
mod encoder;
pub(crate) mod encoded_audio_chunk;
pub(crate) mod encoded_chunk;
pub(crate) mod encoded_video_chunk;
pub(crate) mod image_decoder;
pub(crate) mod image_track;
pub(crate) mod image_track_list;
pub(crate) mod video_color_space;
pub(crate) mod video_decoder;
pub(crate) mod video_encoder;
pub(crate) mod video_frame;
