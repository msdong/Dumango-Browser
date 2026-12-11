/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! ImageTrackList, https://w3c.github.io/webcodecs/#imagetracklist-interface

use core::cell::Cell;

use libjs_rust::api::{GcRefCell, Trace};

use crate::bindings::interface::{Ref, Wrappable};
use crate::bindings::promise::WebIdlPromise;
use crate::bindings::{CallContext, Exception, WebIdlResult};
use crate::web_codecs::image_track::ImageTrack;

#[derive(Trace)]
#[gc(crate = libjs_rust)]
pub(crate) struct ImageTrackList {
    /// [[ready promise]]
    pub(crate) ready: WebIdlPromise,
    /// [[track list]]
    pub(crate) tracks: GcRefCell<Vec<Ref<ImageTrack>>>,
    /// [[selected index]]
    #[gc(untraced)]
    pub(crate) selected_index: Cell<i32>,
}

impl Wrappable for ImageTrackList {}

impl ImageTrackList {
    pub(crate) fn ready(&self, _: &mut CallContext) -> WebIdlResult<WebIdlPromise> {
        Ok(self.ready)
    }

    pub(crate) fn length(&self, _: &mut CallContext) -> WebIdlResult<u32> {
        Ok(u32::try_from(self.tracks.borrow().len()).unwrap_or(u32::MAX))
    }

    pub(crate) fn selected_index(&self, _: &mut CallContext) -> WebIdlResult<i32> {
        Ok(self.selected_index.get())
    }

    /// https://w3c.github.io/webcodecs/#dom-imagetracklist-selectedtrack
    pub(crate) fn selected_track(&self, _: &mut CallContext) -> WebIdlResult<Option<Ref<ImageTrack>>> {
        // 1. If [[selected index]] is -1, return null.
        // 2. Otherwise, return the ImageTrack from [[track list]] at the position indicated by [[selected index]].
        let index = self.selected_index.get();
        Ok(usize::try_from(index)
            .ok()
            .and_then(|index| self.tracks.borrow().get(index).copied()))
    }

    pub(crate) fn item(&self, _: &mut CallContext, index: u32) -> WebIdlResult<Ref<ImageTrack>> {
        self.tracks
            .borrow()
            .get(index as usize)
            .copied()
            .ok_or_else(|| Exception::RangeError(ak::Utf16String::from_utf8("The track index is out of range")))
    }
}
