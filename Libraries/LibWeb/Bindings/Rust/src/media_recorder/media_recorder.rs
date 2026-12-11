/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! https://w3c.github.io/mediacapture-record/#mediarecorder-api

/// The enumeration BitrateMode of MediaRecorder/MediaRecorder.idl, which AudioEncoderConfig names.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub(crate) enum BitrateMode {
    Constant,
    Variable,
}
