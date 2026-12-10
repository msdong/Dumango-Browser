/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! VideoColorSpace, https://w3c.github.io/webcodecs/#videocolorspace

use libjs_rust::api::Trace;

use crate::bindings::interface::Wrappable;
use crate::bindings::{CallContext, WebIdlResult};

/// The enumeration VideoColorPrimaries of WebCodecs/VideoColorSpace.idl.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub(crate) enum VideoColorPrimaries {
    Bt709,
    Bt470bg,
    Smpte170m,
    Bt2020,
    Smpte432,
}

/// The enumeration VideoTransferCharacteristics of WebCodecs/VideoColorSpace.idl.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub(crate) enum VideoTransferCharacteristics {
    Bt709,
    Smpte170m,
    Iec6196621,
    Linear,
    Pq,
    Hlg,
}

/// The enumeration VideoMatrixCoefficients of WebCodecs/VideoColorSpace.idl.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub(crate) enum VideoMatrixCoefficients {
    Rgb,
    Bt709,
    Bt470bg,
    Smpte170m,
    Bt2020Ncl,
}

/// The dictionary VideoColorSpaceInit of WebCodecs/VideoColorSpace.idl, whose members the bindings convert.
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub(crate) struct VideoColorSpaceInit {
    pub(crate) primaries: Option<VideoColorPrimaries>,
    pub(crate) transfer: Option<VideoTransferCharacteristics>,
    pub(crate) matrix: Option<VideoMatrixCoefficients>,
    pub(crate) full_range: Option<bool>,
}

#[derive(Trace)]
#[gc(crate = libjs_rust)]
pub(crate) struct VideoColorSpace {
    #[gc(untraced)]
    init: VideoColorSpaceInit,
}

impl Wrappable for VideoColorSpace {}

impl VideoColorSpace {
    // https://w3c.github.io/webcodecs/#dom-videocolorspace-videocolorspace
    pub(crate) fn construct(_: &mut CallContext, init: VideoColorSpaceInit) -> WebIdlResult<Self> {
        // 1. Let c be a new VideoColorSpace object, initialized as follows:
        //     1. Assign init.primaries to [[primaries]].
        //     2. Assign init.transfer to [[transfer]].
        //     3. Assign init.matrix to [[matrix]].
        //     4. Assign init.fullRange to [[full range]].
        // 2. Return c.
        Ok(Self { init })
    }

    /// A VideoColorSpace with the members of the init.
    pub(crate) fn from_init(init: VideoColorSpaceInit) -> Self {
        Self { init }
    }

    // https://w3c.github.io/webcodecs/#dom-videocolorspace-primaries
    pub(crate) fn primaries(&self, _: &mut CallContext) -> WebIdlResult<Option<VideoColorPrimaries>> {
        Ok(self.init.primaries)
    }

    // https://w3c.github.io/webcodecs/#dom-videocolorspace-transfer
    pub(crate) fn transfer(&self, _: &mut CallContext) -> WebIdlResult<Option<VideoTransferCharacteristics>> {
        Ok(self.init.transfer)
    }

    // https://w3c.github.io/webcodecs/#dom-videocolorspace-matrix
    pub(crate) fn matrix(&self, _: &mut CallContext) -> WebIdlResult<Option<VideoMatrixCoefficients>> {
        Ok(self.init.matrix)
    }

    // https://w3c.github.io/webcodecs/#dom-videocolorspace-fullrange
    pub(crate) fn full_range(&self, _: &mut CallContext) -> WebIdlResult<Option<bool>> {
        Ok(self.init.full_range)
    }
}
