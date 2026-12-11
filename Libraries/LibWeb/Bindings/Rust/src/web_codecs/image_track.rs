/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! ImageTrack, https://w3c.github.io/webcodecs/#imagetrack-interface

use core::cell::Cell;

use libjs_rust::api::Trace;

use crate::bindings::interface::{Ref, Wrappable};
use crate::bindings::{CallContext, WebIdlResult};
use crate::web_codecs::image_decoder::ImageDecoder;

#[derive(Trace)]
#[gc(crate = libjs_rust)]
pub(crate) struct ImageTrack {
    /// [[ImageDecoder]], which also owns the [[ImageTrackList]] that lists this track.
    pub(crate) decoder: Ref<ImageDecoder>,
    /// The position of the track in the [[track list]] of its [[ImageTrackList]].
    #[gc(untraced)]
    pub(crate) index: usize,
    /// [[animated]]
    #[gc(untraced)]
    pub(crate) animated: bool,
    /// [[frame count]]
    #[gc(untraced)]
    pub(crate) frame_count: Cell<u32>,
    /// [[repetition count]]
    #[gc(untraced)]
    pub(crate) repetition_count: f32,
    /// [[selected]]
    #[gc(untraced)]
    pub(crate) selected: Cell<bool>,
}

impl Wrappable for ImageTrack {}

impl ImageTrack {
    pub(crate) fn animated(&self, _: &mut CallContext) -> WebIdlResult<bool> {
        Ok(self.animated)
    }

    pub(crate) fn frame_count(&self, _: &mut CallContext) -> WebIdlResult<u32> {
        Ok(self.frame_count.get())
    }

    pub(crate) fn repetition_count(&self, _: &mut CallContext) -> WebIdlResult<f32> {
        Ok(self.repetition_count)
    }

    pub(crate) fn selected(&self, _: &mut CallContext) -> WebIdlResult<bool> {
        Ok(self.selected.get())
    }

    /// https://w3c.github.io/webcodecs/#dom-imagetrack-selected
    pub(crate) fn set_selected(&self, cx: &mut CallContext, value: bool) -> WebIdlResult<()> {
        ImageDecoder::select_track(self.decoder, cx.vm(), self, value);
        Ok(())
    }
}
