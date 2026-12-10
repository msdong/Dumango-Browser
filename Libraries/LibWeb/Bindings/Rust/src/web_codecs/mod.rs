/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! WebCodecs, https://w3c.github.io/webcodecs/

pub(crate) mod audio_data;
pub(crate) mod audio_decoder;
mod byte_codec;
mod decoder;
pub(crate) mod encoded_audio_chunk;
pub(crate) mod encoded_chunk;
pub(crate) mod encoded_video_chunk;
pub(crate) mod video_color_space;
pub(crate) mod video_decoder;
pub(crate) mod video_frame;
