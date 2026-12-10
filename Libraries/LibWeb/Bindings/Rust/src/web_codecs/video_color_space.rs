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

const PRIMARIES: [VideoColorPrimaries; 5] = [
    VideoColorPrimaries::Bt709,
    VideoColorPrimaries::Bt470bg,
    VideoColorPrimaries::Smpte170m,
    VideoColorPrimaries::Bt2020,
    VideoColorPrimaries::Smpte432,
];

const TRANSFERS: [VideoTransferCharacteristics; 6] = [
    VideoTransferCharacteristics::Bt709,
    VideoTransferCharacteristics::Smpte170m,
    VideoTransferCharacteristics::Iec6196621,
    VideoTransferCharacteristics::Linear,
    VideoTransferCharacteristics::Pq,
    VideoTransferCharacteristics::Hlg,
];

const MATRICES: [VideoMatrixCoefficients; 5] = [
    VideoMatrixCoefficients::Rgb,
    VideoMatrixCoefficients::Bt709,
    VideoMatrixCoefficients::Bt470bg,
    VideoMatrixCoefficients::Smpte170m,
    VideoMatrixCoefficients::Bt2020Ncl,
];

/// The index of the member in the list, plus one, or 0 for none.
fn encode_member<T: PartialEq + Copy>(members: &[T], value: Option<T>) -> u8 {
    value.map_or(0, |value| {
        members.iter().position(|member| *member == value).map_or(0, |index| index as u8 + 1)
    })
}

/// The member that encode_member() gave the byte for, or None for a byte that names no member.
fn decode_member<T: Copy>(members: &[T], byte: u8) -> Option<Option<T>> {
    match byte {
        0 => Some(None),
        _ => members.get(usize::from(byte) - 1).map(|member| Some(*member)),
    }
}

impl VideoColorSpaceInit {
    /// The members as four bytes, as a frame that is serialized or transferred keeps them.
    pub(crate) fn encode(&self) -> [u8; 4] {
        [
            encode_member(&PRIMARIES, self.primaries),
            encode_member(&TRANSFERS, self.transfer),
            encode_member(&MATRICES, self.matrix),
            encode_member(&[false, true], self.full_range),
        ]
    }

    /// The members that encode() gave the bytes for, or None for bytes that it does not give.
    pub(crate) fn decode(bytes: [u8; 4]) -> Option<Self> {
        Some(Self {
            primaries: decode_member(&PRIMARIES, bytes[0])?,
            transfer: decode_member(&TRANSFERS, bytes[1])?,
            matrix: decode_member(&MATRICES, bytes[2])?,
            full_range: decode_member(&[false, true], bytes[3])?,
        })
    }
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
