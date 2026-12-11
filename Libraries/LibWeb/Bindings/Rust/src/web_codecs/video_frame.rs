/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! VideoFrame, https://w3c.github.io/webcodecs/#videoframe-interface

use core::cell::{Cell, RefCell};
use core::ffi::c_void;
use std::rc::Rc;

use ak::Utf16String;
use libcompositing_rust::display_list::canvas_2d_recorder::ColorSpace;
use libgfx_rust::image_frame::ImageFrameHandle;
use libjs_rust::api::{ArrayBuffer, Gc, GcRefCell, MarkedVec, Realm, Trace};

use crate::bindings::conversions::{BufferSource, ToJs, sequence_to_js};
use crate::bindings::interface::{Ref, Wrappable, allocate};
use crate::bindings::promise::{WebIdlPromise, create_rejected_promise_from_exception, create_resolved_promise};
use crate::bindings::structured_data::{
    Serializable, SerializationReader, SerializationWriter, TransferDataReader, TransferDataWriter, Transferable,
};
use crate::bindings::{CallContext, Exception, WebIdlResult};
use crate::geometry::dom_rect_read_only::{DOMRectInit, DOMRectReadOnly};
use crate::html::canvas_draw_image::CanvasImageSource;
use crate::html::canvas_pattern::read_back_current_video_frame;
use crate::html::image_bitmap::{create_frame_from_pixels, tightly_packed_frame_bytes};
use crate::html::predefined_color_space::PredefinedColorSpace;
use crate::web_codecs::byte_codec::{ByteReader, ByteWriter};
use crate::web_codecs::encoded_chunk::{data_clone_error, take_chunk_data};
use crate::web_codecs::video_color_space::{
    VideoColorPrimaries, VideoColorSpace, VideoColorSpaceInit, VideoMatrixCoefficients, VideoTransferCharacteristics,
};
use crate::webidl::buffers::AllowSharedBufferSource;

/// The enumeration AlphaOption of WebCodecs/VideoFrame.idl.
#[derive(Clone, Copy, PartialEq, Eq, Debug, Default)]
pub(crate) enum AlphaOption {
    #[default]
    Keep,
    Discard,
}

/// The enumeration VideoPixelFormat of WebCodecs/VideoFrame.idl.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub(crate) enum VideoPixelFormat {
    I420,
    I420P10,
    I420P12,
    I420A,
    I420AP10,
    I420AP12,
    I422,
    I422P10,
    I422P12,
    I422A,
    I422AP10,
    I422AP12,
    I444,
    I444P10,
    I444P12,
    I444A,
    I444AP10,
    I444AP12,
    NV12,
    RGBA,
    RGBX,
    BGRA,
    BGRX,
}

const PIXEL_FORMATS: [VideoPixelFormat; 23] = {
    use VideoPixelFormat::*;
    [
        I420, I420P10, I420P12, I420A, I420AP10, I420AP12, I422, I422P10, I422P12, I422A, I422AP10, I422AP12, I444,
        I444P10, I444P12, I444A, I444AP10, I444AP12, NV12, RGBA, RGBX, BGRA, BGRX,
    ]
};

/// A plane of a pixel format: the bytes of each sample, including every component stored at its position, and its
/// horizontal and vertical sub-sampling factors.
#[derive(Clone, Copy)]
struct Plane {
    sample_bytes: u32,
    sample_width: u32,
    sample_height: u32,
}

const fn plane(sample_bytes: u32, sample_width: u32, sample_height: u32) -> Plane {
    Plane {
        sample_bytes,
        sample_width,
        sample_height,
    }
}

impl VideoPixelFormat {
    /// The planes of the format, in order.
    fn planes(self) -> Vec<Plane> {
        use VideoPixelFormat::*;
        let (bytes, sample_width, sample_height, alpha) = match self {
            RGBA | RGBX | BGRA | BGRX => return vec![plane(4, 1, 1)],
            NV12 => return vec![plane(1, 1, 1), plane(2, 2, 2)],
            I420 => (1, 2, 2, false),
            I420P10 | I420P12 => (2, 2, 2, false),
            I420A => (1, 2, 2, true),
            I420AP10 | I420AP12 => (2, 2, 2, true),
            I422 => (1, 2, 1, false),
            I422P10 | I422P12 => (2, 2, 1, false),
            I422A => (1, 2, 1, true),
            I422AP10 | I422AP12 => (2, 2, 1, true),
            I444 => (1, 1, 1, false),
            I444P10 | I444P12 => (2, 1, 1, false),
            I444A => (1, 1, 1, true),
            I444AP10 | I444AP12 => (2, 1, 1, true),
        };
        let mut planes = vec![
            plane(bytes, 1, 1),
            plane(bytes, sample_width, sample_height),
            plane(bytes, sample_width, sample_height),
        ];
        if alpha {
            planes.push(plane(bytes, 1, 1));
        }
        planes
    }

    /// https://w3c.github.io/webcodecs/#rgb-format
    fn is_rgb(self) -> bool {
        matches!(self, Self::RGBA | Self::RGBX | Self::BGRA | Self::BGRX)
    }

    fn is_bgr(self) -> bool {
        matches!(self, Self::BGRA | Self::BGRX)
    }

    /// Whether the format has no alpha.
    fn is_opaque(self) -> bool {
        self.equivalent_opaque_format() == self
    }

    /// https://w3c.github.io/webcodecs/#equivalent-opaque-format
    fn equivalent_opaque_format(self) -> Self {
        use VideoPixelFormat::*;
        match self {
            I420A => I420,
            I420AP10 => I420P10,
            I420AP12 => I420P12,
            I422A => I422,
            I422AP10 => I422P10,
            I422AP12 => I422P12,
            I444A => I444,
            I444AP10 => I444P10,
            I444AP12 => I444P12,
            RGBA => RGBX,
            BGRA => BGRX,
            other => other,
        }
    }

    /// The bits of each sample of a YUV format, which a format of more than 8 stores in the low bits of two bytes.
    fn bit_depth(self) -> u32 {
        use VideoPixelFormat::*;
        match self {
            I420P10 | I420AP10 | I422P10 | I422AP10 | I444P10 | I444AP10 => 10,
            I420P12 | I420AP12 | I422P12 | I422AP12 | I444P12 | I444AP12 => 12,
            _ => 8,
        }
    }
}

/// The dictionary VideoFrameMetadata of WebCodecs/VideoFrame.idl, which has no members yet.
#[derive(Clone, Copy, Default)]
pub(crate) struct VideoFrameMetadata {}

/// The dictionary PlaneLayout of WebCodecs/VideoFrame.idl.
#[derive(Clone, Copy, Debug)]
pub(crate) struct PlaneLayout {
    pub(crate) offset: u32,
    pub(crate) stride: u32,
}

/// The dictionary VideoFrameInit of WebCodecs/VideoFrame.idl, whose members the bindings convert.
pub(crate) struct VideoFrameInit {
    pub(crate) duration: Option<u64>,
    pub(crate) timestamp: Option<i64>,
    pub(crate) alpha: AlphaOption,
    pub(crate) visible_rect: Option<DOMRectInit>,
    pub(crate) rotation: f64,
    pub(crate) flip: bool,
    pub(crate) display_width: Option<u32>,
    pub(crate) display_height: Option<u32>,
    pub(crate) metadata: Option<VideoFrameMetadata>,
}

/// The dictionary VideoFrameBufferInit of WebCodecs/VideoFrame.idl, whose members the bindings convert.
pub(crate) struct VideoFrameBufferInit<'vm> {
    pub(crate) format: VideoPixelFormat,
    pub(crate) coded_width: u32,
    pub(crate) coded_height: u32,
    pub(crate) timestamp: i64,
    pub(crate) duration: Option<u64>,
    pub(crate) layout: Option<Vec<PlaneLayout>>,
    pub(crate) visible_rect: Option<DOMRectInit>,
    pub(crate) rotation: f64,
    pub(crate) flip: bool,
    pub(crate) display_width: Option<u32>,
    pub(crate) display_height: Option<u32>,
    pub(crate) color_space: Option<VideoColorSpaceInit>,
    pub(crate) transfer: MarkedVec<'vm, Gc<ArrayBuffer>>,
    pub(crate) metadata: Option<VideoFrameMetadata>,
}

/// The dictionary VideoFrameCopyToOptions of WebCodecs/VideoFrame.idl, whose members the bindings convert.
pub(crate) struct VideoFrameCopyToOptions {
    pub(crate) rect: Option<DOMRectInit>,
    pub(crate) layout: Option<Vec<PlaneLayout>>,
    pub(crate) format: Option<VideoPixelFormat>,
    pub(crate) color_space: Option<PredefinedColorSpace>,
}

/// https://w3c.github.io/webcodecs/#computed-plane-layout
#[derive(Clone, Copy)]
struct ComputedPlaneLayout {
    destination_offset: u32,
    destination_stride: u32,
    source_top: u32,
    source_height: u32,
    source_left_bytes: u32,
    source_width_bytes: u32,
}

/// https://w3c.github.io/webcodecs/#combined-buffer-layout
struct CombinedBufferLayout {
    allocation_size: u32,
    computed_layouts: Vec<ComputedPlaneLayout>,
}

/// A rectangle of pixels, as the internal slots of a frame hold it.
#[derive(Clone, Copy, PartialEq, Debug, Default)]
struct PixelRect {
    x: f64,
    y: f64,
    width: f64,
    height: f64,
}

impl PixelRect {
    fn from_init(init: &DOMRectInit) -> Self {
        Self {
            x: init.x,
            y: init.y,
            width: init.width,
            height: init.height,
        }
    }

    fn coded(width: u32, height: u32) -> Self {
        Self {
            x: 0.0,
            y: 0.0,
            width: f64::from(width),
            height: f64::from(height),
        }
    }

    fn has_negative_or_non_finite_attribute(&self) -> bool {
        [self.x, self.y, self.width, self.height]
            .iter()
            .any(|value| !value.is_finite() || *value < 0.0)
    }
}

/// A media resource: the pixels of a frame in a recognized format, each plane in tightly packed rows of its samples.
struct MediaResource {
    format: VideoPixelFormat,
    coded_width: u32,
    coded_height: u32,
    planes: Vec<Box<[u8]>>,
    color_space: VideoColorSpaceInit,
}

impl MediaResource {
    /// The stride, the bytes from one row to the next, of the plane at the index.
    fn stride(&self, plane_index: usize) -> usize {
        let plane = self.format.planes()[plane_index];
        self.coded_width.div_ceil(plane.sample_width) as usize * plane.sample_bytes as usize
    }

    fn rows(&self, plane_index: usize) -> usize {
        let plane = self.format.planes()[plane_index];
        self.coded_height.div_ceil(plane.sample_height) as usize
    }

    /// The component of the sample at the column and row of the plane, scaled to 8 bits.
    fn sample(&self, plane_index: usize, column: usize, row: usize, component: usize) -> u8 {
        let plane = self.format.planes()[plane_index];
        let bytes_per_component = if self.format.bit_depth() > 8 { 2 } else { 1 };
        let components = plane.sample_bytes as usize / bytes_per_component;
        let offset = row * self.stride(plane_index) + (column * components + component) * bytes_per_component;
        let data = &self.planes[plane_index];
        let byte = |index: usize| data.get(index).copied().unwrap_or(0);
        if bytes_per_component == 1 {
            return byte(offset);
        }
        let value = u16::from_le_bytes([byte(offset), byte(offset + 1)]);
        (u32::from(value) >> (self.format.bit_depth() - 8)).min(255) as u8
    }

    /// The pixels of the rectangle in sRGB, four bytes each, as red, green, blue and alpha, or as blue, green, red and
    /// alpha for `bgr`, with an opaque alpha for `opaque`, in rows `width * 4` bytes apart.
    fn rgb_pixels(&self, rect: PixelRect, bgr: bool, opaque: bool) -> Vec<u8> {
        let left = rect.x as usize;
        let top = rect.y as usize;
        let width = rect.width as usize;
        let height = rect.height as usize;
        let mut pixels = Vec::with_capacity(width * height * 4);
        let opaque = opaque || self.format.is_opaque();
        let mut push = |red: u8, green: u8, blue: u8, alpha: u8| {
            if bgr {
                pixels.extend_from_slice(&[blue, green, red, alpha]);
            } else {
                pixels.extend_from_slice(&[red, green, blue, alpha]);
            }
        };

        if self.format.is_rgb() {
            let stride = self.stride(0);
            for row in top..top + height {
                for column in left..left + width {
                    let offset = row * stride + column * 4;
                    let Some(source) = self.planes[0].get(offset..offset + 4) else {
                        push(0, 0, 0, 255);
                        continue;
                    };
                    let (red, green, blue) = if self.format.is_bgr() {
                        (source[2], source[1], source[0])
                    } else {
                        (source[0], source[1], source[2])
                    };
                    push(red, green, blue, if opaque { 255 } else { source[3] });
                }
            }
            return pixels;
        }

        // The coefficients of the matrix of the color space, which defaults to that of BT.709 as the REC709 Color
        // Space has it.
        let (kr, kb) = match self.color_space.matrix {
            Some(VideoMatrixCoefficients::Bt470bg | VideoMatrixCoefficients::Smpte170m) => (0.299, 0.114),
            Some(VideoMatrixCoefficients::Bt2020Ncl) => (0.2627, 0.0593),
            _ => (0.2126, 0.0722),
        };
        let full_range = self.color_space.full_range.unwrap_or(false);
        let planes = self.format.planes();
        let chroma_plane = planes[1];
        let interleaved = self.format == VideoPixelFormat::NV12;
        let to_byte = |value: f64| (value * 255.0).round().clamp(0.0, 255.0) as u8;
        for row in top..top + height {
            for column in left..left + width {
                let y = f64::from(self.sample(0, column, row, 0));
                let chroma_column = column / chroma_plane.sample_width as usize;
                let chroma_row = row / chroma_plane.sample_height as usize;
                let (u, v) = if interleaved {
                    (
                        f64::from(self.sample(1, chroma_column, chroma_row, 0)),
                        f64::from(self.sample(1, chroma_column, chroma_row, 1)),
                    )
                } else {
                    (
                        f64::from(self.sample(1, chroma_column, chroma_row, 0)),
                        f64::from(self.sample(2, chroma_column, chroma_row, 0)),
                    )
                };
                let (luma, cb, cr) = if full_range {
                    (y / 255.0, (u - 128.0) / 255.0, (v - 128.0) / 255.0)
                } else {
                    ((y - 16.0) / 219.0, (u - 128.0) / 224.0, (v - 128.0) / 224.0)
                };
                let red = luma + 2.0 * (1.0 - kr) * cr;
                let blue = luma + 2.0 * (1.0 - kb) * cb;
                let green = (luma - kr * red - kb * blue) / (1.0 - kr - kb);
                let alpha = if opaque { 255 } else { self.sample(3, column, row, 0) };
                push(to_byte(red), to_byte(green), to_byte(blue), alpha);
            }
        }
        pixels
    }
}

/// The internal slots of a frame, which close() resets.
#[derive(Clone)]
struct FrameState {
    /// [[resource reference]], which is None for a closed frame.
    resource: Option<Rc<MediaResource>>,
    format: Option<VideoPixelFormat>,
    coded_width: u32,
    coded_height: u32,
    visible_rect: PixelRect,
    rotation: f64,
    flip: bool,
    display_width: u32,
    display_height: u32,
    duration: Option<u64>,
    timestamp: i64,
    color_space: VideoColorSpaceInit,
    metadata: VideoFrameMetadata,
    /// The frame of sRGB pixels of the visible rectangle, rotated and flipped, that a canvas draws.
    image: Option<ImageFrameHandle>,
}

/// https://w3c.github.io/webcodecs/#videoframe-copy-videoframe-metadata
fn copy_metadata(metadata: Option<VideoFrameMetadata>) -> VideoFrameMetadata {
    // 1. Let metadataCopySerialized be StructuredSerialize(metadata).
    // 2. Let metadataCopy be StructuredDeserialize(metadataCopySerialized, the current Realm).
    // 3. Return metadataCopy.
    // NB: VideoFrameMetadata has no members yet, so a copy is the dictionary itself.
    metadata.unwrap_or_default()
}

/// https://w3c.github.io/webcodecs/#display-p3-color-space
/// The sRGB color as the same color in Display P3, which has the same transfer function and wider primaries.
fn srgb_to_display_p3(red: u8, green: u8, blue: u8) -> (u8, u8, u8) {
    let to_linear = |value: u8| {
        let value = f64::from(value) / 255.0;
        if value <= 0.04045 {
            value / 12.92
        } else {
            ((value + 0.055) / 1.055).powf(2.4)
        }
    };
    let from_linear = |value: f64| {
        let value = value.clamp(0.0, 1.0);
        let encoded = if value <= 0.0031308 {
            value * 12.92
        } else {
            1.055 * value.powf(1.0 / 2.4) - 0.055
        };
        (encoded * 255.0).round() as u8
    };
    let (red, green, blue) = (to_linear(red), to_linear(green), to_linear(blue));
    (
        from_linear(0.822_462_1 * red + 0.177_538_0 * green),
        from_linear(0.033_194_1 * red + 0.966_805_8 * green),
        from_linear(0.017_082_7 * red + 0.072_397_4 * green + 0.910_519_9 * blue),
    )
}

#[derive(Trace)]
#[gc(crate = libjs_rust)]
pub(crate) struct VideoFrame {
    #[gc(untraced)]
    state: RefCell<FrameState>,
    /// [[Detached]], which close() and a transfer set.
    #[gc(untraced)]
    detached: Cell<bool>,
    /// [[color space]] as an object, made when it is first asked for.
    color_space: GcRefCell<Option<Ref<VideoColorSpace>>>,
}

impl Wrappable for VideoFrame {}

fn invalid_state_error(message: &str) -> Exception {
    Exception::Dom("InvalidStateError", Utf16String::from_utf8(message))
}

fn not_supported_error(message: &str) -> Exception {
    Exception::Dom("NotSupportedError", Utf16String::from_utf8(message))
}

/// https://w3c.github.io/webcodecs/#srgb-color-space
const SRGB_COLOR_SPACE: VideoColorSpaceInit = VideoColorSpaceInit {
    primaries: Some(VideoColorPrimaries::Bt709),
    transfer: Some(VideoTransferCharacteristics::Iec6196621),
    matrix: Some(VideoMatrixCoefficients::Rgb),
    full_range: Some(true),
};

/// https://w3c.github.io/webcodecs/#rec709-color-space
const REC709_COLOR_SPACE: VideoColorSpaceInit = VideoColorSpaceInit {
    primaries: Some(VideoColorPrimaries::Bt709),
    transfer: Some(VideoTransferCharacteristics::Bt709),
    matrix: Some(VideoMatrixCoefficients::Bt709),
    full_range: Some(false),
};

/// https://w3c.github.io/webcodecs/#videoframe-pick-color-space
fn pick_color_space(
    override_color_space: Option<VideoColorSpaceInit>,
    format: VideoPixelFormat,
) -> VideoColorSpaceInit {
    // 1. If overrideColorSpace is provided, return a new VideoColorSpace constructed with overrideColorSpace.
    if let Some(color_space) = override_color_space {
        return color_space;
    }
    // 2. Otherwise, if [[format]] is an RGB format return a new instance of the sRGB Color Space
    if format.is_rgb() {
        return SRGB_COLOR_SPACE;
    }
    // 3. Otherwise, return a new instance of the REC709 Color Space.
    REC709_COLOR_SPACE
}

/// https://w3c.github.io/webcodecs/#videoframe-verify-rect-offset-alignment
fn verify_rect_offset_alignment(format: Option<VideoPixelFormat>, rect: PixelRect) -> bool {
    // 1. If format is null, return true.
    let Some(format) = format else {
        return true;
    };
    // 2.-4. For each plane of format, if rect.x is not a multiple of its horizontal sub-sampling factor, or rect.y not
    //       one of its vertical one, return false.
    // 5. Return true.
    format
        .planes()
        .iter()
        .all(|plane| rect.x % f64::from(plane.sample_width) == 0.0 && rect.y % f64::from(plane.sample_height) == 0.0)
}

/// https://w3c.github.io/webcodecs/#videoframe-parse-visible-rect
fn parse_visible_rect(
    default_rect: PixelRect,
    override_rect: Option<PixelRect>,
    coded_width: u32,
    coded_height: u32,
    format: Option<VideoPixelFormat>,
) -> WebIdlResult<PixelRect> {
    // 1. Let sourceRect be defaultRect
    let mut source_rect = default_rect;
    // 2. If overrideRect is not undefined:
    if let Some(override_rect) = override_rect {
        // 1. If any attribute of overrideRect is negative or not finite, return a TypeError.
        if override_rect.has_negative_or_non_finite_attribute() {
            return Err(Exception::type_error(
                "The rectangle has a negative or non-finite attribute",
            ));
        }
        // 2. If either of overrideRect.width or height is 0, return a TypeError.
        if override_rect.width == 0.0 || override_rect.height == 0.0 {
            return Err(Exception::type_error("The rectangle is empty"));
        }
        // 3. If the sum of overrideRect.x and overrideRect.width is greater than codedWidth, return a TypeError.
        // 4. If the sum of overrideRect.y and overrideRect.height is greater than codedHeight, return a TypeError.
        if override_rect.x + override_rect.width > f64::from(coded_width)
            || override_rect.y + override_rect.height > f64::from(coded_height)
        {
            return Err(Exception::type_error("The rectangle reaches past the coded size"));
        }
        // 5. Assign overrideRect to sourceRect.
        source_rect = override_rect;
    }
    // 3. Let validAlignment be the result of running the Verify Rect Offset Alignment algorithm with format and
    //    sourceRect.
    // 4. If validAlignment is false, throw a TypeError.
    if !verify_rect_offset_alignment(format, source_rect) {
        return Err(Exception::type_error(
            "The rectangle is not aligned to the sub-sampling of the format",
        ));
    }
    // 5. Return sourceRect.
    Ok(source_rect)
}

/// https://w3c.github.io/webcodecs/#videoframe-compute-layout-and-allocation-size
fn compute_layout_and_allocation_size(
    parsed_rect: PixelRect,
    format: VideoPixelFormat,
    layout: Option<&[PlaneLayout]>,
) -> WebIdlResult<CombinedBufferLayout> {
    let too_large = || Exception::type_error("The frame is too large");
    let to_u32 = |value: u64| u32::try_from(value).map_err(|_| too_large());
    // 1. Let numPlanes be the number of planes as defined by format.
    let planes = format.planes();
    // 2. If layout is not undefined and its length does not equal numPlanes, throw a TypeError.
    if layout.is_some_and(|layout| layout.len() != planes.len()) {
        return Err(Exception::type_error(
            "The layout does not have one entry for each plane",
        ));
    }
    // 3. Let minAllocationSize be 0.
    let mut min_allocation_size: u64 = 0;
    // 4. Let computedLayouts be a new list.
    let mut computed_layouts: Vec<ComputedPlaneLayout> = Vec::new();
    // 5. Let endOffsets be a new list.
    let mut end_offsets: Vec<u64> = Vec::new();
    let truncated = |value: f64| value.trunc() as u64;
    // 6.-7. For each plane:
    for (plane_index, plane) in planes.iter().enumerate() {
        let sample_width = u64::from(plane.sample_width);
        let sample_height = u64::from(plane.sample_height);
        let sample_bytes = u64::from(plane.sample_bytes);
        // 6. Set computedLayout's sourceTop to the result of the division of truncated parsedRect.y by sampleHeight,
        //    rounded up to the nearest integer.
        let source_top = to_u32(truncated(parsed_rect.y).div_ceil(sample_height))?;
        // 7. Set computedLayout's sourceHeight to the result of the division of truncated parsedRect.height by
        //    sampleHeight, rounded up to the nearest integer.
        let source_height = to_u32(truncated(parsed_rect.height).div_ceil(sample_height))?;
        // 8. Set computedLayout's sourceLeftBytes to the result of the integer division of truncated parsedRect.x by
        //    sampleWidth, multiplied by sampleBytes.
        let source_left_bytes = to_u32(truncated(parsed_rect.x) / sample_width * sample_bytes)?;
        // 9. Set computedLayout's sourceWidthBytes to the result of the integer division of truncated
        //    parsedRect.width by sampleWidth, multiplied by sampleBytes.
        // NB: The width is rounded up, as browsers do, so that a sub-sampled plane of an odd width keeps its last
        //     sample.
        let source_width_bytes = to_u32(truncated(parsed_rect.width).div_ceil(sample_width) * sample_bytes)?;
        let (destination_offset, destination_stride) = if let Some(layout) = layout {
            // 10. If layout is not undefined:
            //     1. Let planeLayout be the PlaneLayout in layout at position planeIndex.
            let plane_layout = layout[plane_index];
            //     2. If planeLayout.stride is less than computedLayout's sourceWidthBytes, return a TypeError.
            if plane_layout.stride < source_width_bytes {
                return Err(Exception::type_error(
                    "A stride of the layout is smaller than a row of its plane",
                ));
            }
            //     3. Assign planeLayout.offset to computedLayout's destinationOffset.
            //     4. Assign planeLayout.stride to computedLayout's destinationStride.
            (plane_layout.offset, plane_layout.stride)
        } else {
            // 11. Otherwise:
            //     1. Assign minAllocationSize to computedLayout's destinationOffset.
            //     2. Assign computedLayout's sourceWidthBytes to computedLayout's destinationStride.
            (to_u32(min_allocation_size)?, source_width_bytes)
        };
        // 12. Let planeSize be the product of multiplying computedLayout's destinationStride and sourceHeight.
        let plane_size = u64::from(destination_stride) * u64::from(source_height);
        // 13. Let planeEnd be the sum of planeSize and computedLayout's destinationOffset.
        let plane_end = plane_size + u64::from(destination_offset);
        // 14. If planeSize or planeEnd is greater than maximum range of unsigned long, return a TypeError.
        if plane_size > u64::from(u32::MAX) || plane_end > u64::from(u32::MAX) {
            return Err(too_large());
        }
        // 15. Append planeEnd to endOffsets.
        end_offsets.push(plane_end);
        // 16. Assign the maximum of minAllocationSize and planeEnd to minAllocationSize.
        min_allocation_size = min_allocation_size.max(plane_end);
        // 17.-18. For each earlier plane, unless one of the two ends before the other starts, return a TypeError.
        for (earlier_plane_index, earlier_layout) in computed_layouts.iter().enumerate() {
            if end_offsets[plane_index] <= u64::from(earlier_layout.destination_offset)
                || end_offsets[earlier_plane_index] <= u64::from(destination_offset)
            {
                continue;
            }
            return Err(Exception::type_error("Two planes of the layout overlap"));
        }
        // 19. Append computedLayout to computedLayouts.
        computed_layouts.push(ComputedPlaneLayout {
            destination_offset,
            destination_stride,
            source_top,
            source_height,
            source_left_bytes,
            source_width_bytes,
        });
    }
    // 8. Let combinedLayout be a new combined buffer layout of computedLayouts and minAllocationSize.
    // 9. Return combinedLayout.
    Ok(CombinedBufferLayout {
        allocation_size: to_u32(min_allocation_size)?,
        computed_layouts,
    })
}

/// https://w3c.github.io/webcodecs/#videoframe-parse-rotation
fn parse_rotation(rotation: f64) -> f64 {
    // NB: Full turns are taken off first, which is exact for every finite double, so that a large rotation keeps its
    //     position within a turn.
    let rotation = rotation.rem_euclid(360.0);
    // 1. Let alignedRotation be the nearest multiple of 90 to rotation, rounding ties towards positive infinity.
    let aligned_rotation = (rotation / 90.0 + 0.5).floor() * 90.0;
    // 2. Let fullTurns be the greatest multiple of 360 less than or equal to alignedRotation.
    // 3. Return alignedRotation - fullTurns.
    aligned_rotation.rem_euclid(360.0)
}

/// https://w3c.github.io/webcodecs/#videoframe-add-rotations
fn add_rotations(base_rotation: f64, base_flip: bool, rotation: f64) -> f64 {
    // 1. If baseFlip is false, let combinedRotation be baseRotation + rotation. Otherwise, let combinedRotation be
    //    baseRotation - rotation.
    let combined_rotation = if base_flip {
        base_rotation - rotation
    } else {
        base_rotation + rotation
    };
    // 2. Let fullTurns be the greatest multiple of 360 less than or equal to combinedRotation.
    let full_turns = (combined_rotation / 360.0).floor() * 360.0;
    // 3. Return combinedRotation - fullTurns.
    combined_rotation - full_turns
}

/// https://w3c.github.io/webcodecs/#validate-videoframeinit
fn validate_video_frame_init(
    init: &VideoFrameInit,
    format: Option<VideoPixelFormat>,
    coded_width: u32,
    coded_height: u32,
) -> bool {
    // 1. If visibleRect exists:
    if let Some(visible_rect) = &init.visible_rect {
        let visible_rect = PixelRect::from_init(visible_rect);
        // 1.-2. If the result of the Verify Rect Offset Alignment with format and visibleRect is false, return false.
        if !verify_rect_offset_alignment(format, visible_rect) {
            return false;
        }
        // 3. If any attribute of visibleRect is negative or not finite, return false.
        if visible_rect.has_negative_or_non_finite_attribute() {
            return false;
        }
        // 4. If visibleRect.width == 0 or visibleRect.height == 0 return false.
        if visible_rect.width == 0.0 || visible_rect.height == 0.0 {
            return false;
        }
        // 5. If visibleRect.y + visibleRect.height > codedHeight, return false.
        // 6. If visibleRect.x + visibleRect.width > codedWidth, return false.
        if visible_rect.y + visible_rect.height > f64::from(coded_height)
            || visible_rect.x + visible_rect.width > f64::from(coded_width)
        {
            return false;
        }
    }
    // 2. If codedWidth = 0 or codedHeight = 0,return false.
    if coded_width == 0 || coded_height == 0 {
        return false;
    }
    // 3. If only one of displayWidth or displayHeight exists, return false.
    if init.display_width.is_some() != init.display_height.is_some() {
        return false;
    }
    // 4. If displayWidth == 0 or displayHeight == 0, return false.
    // 5. Return true.
    init.display_width != Some(0) && init.display_height != Some(0)
}

/// https://w3c.github.io/webcodecs/#valid-videoframebufferinit
fn is_valid_video_frame_buffer_init(init: &VideoFrameBufferInit<'_>) -> bool {
    // 1. If codedWidth = 0 or codedHeight = 0,return false.
    if init.coded_width == 0 || init.coded_height == 0 {
        return false;
    }
    if let Some(visible_rect) = &init.visible_rect {
        let visible_rect = PixelRect::from_init(visible_rect);
        // 2. If any attribute of visibleRect is negative or not finite, return false.
        if visible_rect.has_negative_or_non_finite_attribute() {
            return false;
        }
        // 3. If visibleRect.y + visibleRect.height > codedHeight, return false.
        // 4. If visibleRect.x + visibleRect.width > codedWidth, return false.
        if visible_rect.y + visible_rect.height > f64::from(init.coded_height)
            || visible_rect.x + visible_rect.width > f64::from(init.coded_width)
        {
            return false;
        }
    }
    // 5. If only one of displayWidth or displayHeight exists, return false.
    if init.display_width.is_some() != init.display_height.is_some() {
        return false;
    }
    // 6. If displayWidth = 0 or displayHeight = 0, return false.
    // 7. Return true.
    init.display_width != Some(0) && init.display_height != Some(0)
}

/// https://w3c.github.io/webcodecs/#videoframe-initialize-visible-rect-orientation-and-display-size
fn initialize_visible_rect_orientation_and_display_size(
    init: &VideoFrameInit,
    state: &mut FrameState,
    default_visible_rect: PixelRect,
    base_rotation: f64,
    base_flip: bool,
    default_display_width: u32,
    default_display_height: u32,
) -> WebIdlResult<()> {
    // 1. Let visibleRect be defaultVisibleRect.
    let mut visible_rect = default_visible_rect;
    // 2. If init.visibleRect exists:
    if let Some(init_visible_rect) = &init.visible_rect {
        let init_visible_rect = PixelRect::from_init(init_visible_rect);
        // 1. If any attribute of init.visibleRect is negative or not finite, throw a TypeError.
        if init_visible_rect.has_negative_or_non_finite_attribute() {
            return Err(Exception::type_error(
                "The visible rectangle has a negative or non-finite attribute",
            ));
        }
        // 2. Assign init.visibleRect to visibleRect.
        visible_rect = init_visible_rect;
    }
    // 3. Assign visibleRect's x, y, width, and height, to frame's [[visible left]], [[visible top]], [[visible width]],
    //    and [[visible height]] respectively.
    state.visible_rect = visible_rect;
    // 4. Let rotation be the result of running the Parse Rotation algorithm, with init.rotation.
    let rotation = parse_rotation(init.rotation);
    // 5. Assign the result of running the Add Rotations algorithm, with baseRotation, baseFlip, and rotation, to
    //    frame's [[rotation]].
    state.rotation = add_rotations(base_rotation, base_flip, rotation);
    // 6. If baseFlip is equal to init.flip, assign false to frame's [[flip]]. Otherwise, assign true to frame's
    //    [[flip]].
    state.flip = base_flip != init.flip;
    // 7. If displayWidth and displayHeight exist in init, assign them to [[display width]] and [[display height]]
    //    respectively.
    if let (Some(display_width), Some(display_height)) = (init.display_width, init.display_height) {
        state.display_width = display_width;
        state.display_height = display_height;
        return Ok(());
    }
    // 8. Otherwise:
    //     1.-2. Let widthScale and heightScale be the scales of the default display size, swapped for a base rotation
    //           of 90 or 270, against the default visible rectangle.
    let (width_scale, height_scale) = if base_rotation == 0.0 || base_rotation == 180.0 {
        (
            f64::from(default_display_width) / default_visible_rect.width,
            f64::from(default_display_height) / default_visible_rect.height,
        )
    } else {
        (
            f64::from(default_display_height) / default_visible_rect.width,
            f64::from(default_display_width) / default_visible_rect.height,
        )
    };
    //     3. Let displayWidth be frame's [[visible width]] * widthScale, rounded to the nearest integer.
    //     4. Let displayHeight be frame's [[visible height]] * heightScale, rounded to the nearest integer.
    let display_width = (state.visible_rect.width * width_scale).round();
    let display_height = (state.visible_rect.height * height_scale).round();
    //     5. If displayWidth is equal to 0 or displayHeight is equal to 0, throw a TypeError.
    if !(display_width >= 1.0 && display_height >= 1.0) {
        return Err(Exception::type_error("The display size is empty"));
    }
    let display_width = display_width.min(f64::from(u32::MAX)) as u32;
    let display_height = display_height.min(f64::from(u32::MAX)) as u32;
    //     6.-7. Assign them to [[display width]] and [[display height]], swapped for a rotation of 90 or 270.
    // NB: The rotation is that of the frame, which adds that of the init to the base rotation, as the scales are taken
    //     against the base one; browsers do so.
    if state.rotation == 0.0 || state.rotation == 180.0 {
        state.display_width = display_width;
        state.display_height = display_height;
    } else {
        state.display_width = display_height;
        state.display_height = display_width;
    }
    Ok(())
}

/// The byte length of the buffer source, which is 0 for a detached or out of bounds one.
fn byte_length(source: &BufferSource) -> usize {
    let extent = source.extent();
    if extent.buffer.is_detached() || extent.is_out_of_bounds {
        0
    } else {
        extent.byte_length
    }
}

impl VideoFrame {
    /// A frame that a VideoDecoder output, of tightly packed 4-byte pixels in the format, with the orientation and
    /// display aspect of the decoder's configuration.
    /// https://w3c.github.io/webcodecs/#create-a-videoframe
    #[allow(clippy::too_many_arguments)]
    pub(crate) fn from_decoded(
        realm: Gc<Realm>,
        format: VideoPixelFormat,
        width: u32,
        height: u32,
        pixels: Vec<u8>,
        timestamp: i64,
        duration: Option<u64>,
        display_aspect: Option<(u32, u32)>,
        rotation: f64,
        flip: bool,
    ) -> WebIdlResult<Self> {
        debug_assert!(format.is_rgb());
        let mut resource = MediaResource {
            format,
            coded_width: width,
            coded_height: height,
            planes: vec![pixels.into_boxed_slice()],
            color_space: VideoColorSpaceInit::default(),
        };
        // 1. Let frame be a new VideoFrame, constructed as follows:
        //     1.-4. Assign false to [[Detached]], output to [[resource reference]], and the coded and visible size of
        //           output to [[coded width]], [[coded height]], [[visible left]], [[visible top]], [[visible width]]
        //           and [[visible height]].
        let visible_rect = PixelRect::coded(width, height);
        //     5. If displayAspectWidth and displayAspectHeight exist in the [[active decoder config]], assign the
        //        display size that keeps the visible height and has that aspect ratio; otherwise the visible size.
        let (mut display_width, mut display_height) = match display_aspect {
            Some((aspect_width, aspect_height)) if aspect_width > 0 && aspect_height > 0 => {
                let scaled = (f64::from(height) * f64::from(aspect_width) / f64::from(aspect_height)).round();
                ((scaled as u32).max(1), height)
            }
            _ => (width, height),
        };
        //     6. Assign rotation and flip of the [[active decoder config]] to [[rotation]] and [[flip]], where a
        //        rotation of 90 or 270 swaps the display size.
        let rotation = parse_rotation(rotation);
        if rotation == 90.0 || rotation == 270.0 {
            core::mem::swap(&mut display_width, &mut display_height);
        }
        //     7. Assign timestamp and duration to [[timestamp]] and [[duration]].
        //     8.-9. Assign the format and the color space of the frame, which the decoder hands out as sRGB.
        let color_space = pick_color_space(None, format);
        resource.color_space = color_space;
        let mut state = FrameState {
            resource: Some(Rc::new(resource)),
            format: Some(format),
            coded_width: width,
            coded_height: height,
            visible_rect,
            rotation,
            flip,
            display_width,
            display_height,
            duration,
            timestamp,
            color_space,
            metadata: VideoFrameMetadata::default(),
            image: None,
        };
        state.image = Some(Self::oriented_image_frame(realm, &state)?);
        Ok(Self::from_state(state))
    }

    /// Closes a frame that nobody took.
    pub(crate) fn discard(&self) {
        self.close_frame();
    }

    fn from_state(state: FrameState) -> Self {
        Self {
            state: RefCell::new(state),
            detached: Cell::new(false),
            color_space: GcRefCell::new(None),
        }
    }

    /// The internal slots of an open frame, or an InvalidStateError for a closed one.
    fn open_state(&self) -> WebIdlResult<FrameState> {
        let state = self.state.borrow();
        if state.resource.is_none() {
            return Err(invalid_state_error("The VideoFrame is closed"));
        }
        Ok(state.clone())
    }

    /// The frame of sRGB pixels of the visible rectangle of the frame, rotated clockwise and then flipped
    /// horizontally, that a canvas draws.
    fn oriented_image_frame(realm: Gc<Realm>, state: &FrameState) -> WebIdlResult<ImageFrameHandle> {
        let resource = state.resource.as_ref().expect("an open frame has a resource");
        let rect = state.visible_rect;
        let (width, height) = (rect.width as usize, rect.height as usize);
        let pixels = resource.rgb_pixels(rect, false, false);
        let quarter_turns = (state.rotation / 90.0) as u32 % 4;
        if quarter_turns == 0 && !state.flip {
            return create_frame_from_pixels(realm, width as u32, height as u32, false, &pixels);
        }
        let (oriented_width, oriented_height) = if quarter_turns % 2 == 0 {
            (width, height)
        } else {
            (height, width)
        };
        let mut oriented = vec![0_u8; pixels.len()];
        for y in 0..oriented_height {
            for x in 0..oriented_width {
                // Flip applies after rotation.
                let unflipped_x = if state.flip { oriented_width - 1 - x } else { x };
                let (source_x, source_y) = match quarter_turns {
                    0 => (unflipped_x, y),
                    1 => (y, height - 1 - unflipped_x),
                    2 => (width - 1 - unflipped_x, height - 1 - y),
                    _ => (width - 1 - y, unflipped_x),
                };
                let from = (source_y * width + source_x) * 4;
                let to = (y * oriented_width + x) * 4;
                oriented[to..to + 4].copy_from_slice(&pixels[from..from + 4]);
            }
        }
        create_frame_from_pixels(realm, oriented_width as u32, oriented_height as u32, false, &oriented)
    }

    // https://w3c.github.io/webcodecs/#dom-videoframe-videoframe
    pub(crate) fn construct_from_image(
        cx: &mut CallContext,
        image: CanvasImageSource,
        init: VideoFrameInit,
    ) -> WebIdlResult<Self> {
        // 1. Check the usability of the image argument. If this throws an exception or returns bad, then throw an
        //    InvalidStateError DOMException.
        if !matches!(image.check_usability(), Ok(true)) {
            return Err(invalid_state_error("The image cannot be used"));
        }
        // 2. If image is not origin-clean, then throw a SecurityError DOMException.
        if image.is_not_origin_clean() {
            return Err(Exception::Dom(
                "SecurityError",
                Utf16String::from_utf8("The image is not origin-clean"),
            ));
        }

        // 3. Let frame be a new VideoFrame.
        // 5. Switch on image:
        //     - HTMLImageElement, SVGImageElement, HTMLCanvasElement, ImageBitmap, OffscreenCanvas:
        //         1. If timestamp does not exist in init, throw a TypeError.
        //     - HTMLVideoElement: the frame at the current playback position.
        // NB: The frame of a video does not tell its time here, so it takes the timestamp of the init, or 0.
        //     - VideoFrame: Run the Initialize Frame From Other Frame algorithm with init, frame, and image.
        if let CanvasImageSource::VideoFrame(other_frame) = image {
            return Self::initialize_frame_from_other_frame(cx.realm(), &init, &other_frame.open_state()?);
        }
        let is_video = matches!(image, CanvasImageSource::HTMLVideoElement(_));
        if !is_video && init.timestamp.is_none() {
            return Err(Exception::type_error("A VideoFrame of an image needs a timestamp"));
        }
        //         2. Let resource be a new media resource containing a copy of image's bitmap data.
        let frame = match image {
            CanvasImageSource::HTMLVideoElement(video) => read_back_current_video_frame(video, ColorSpace::Srgb),
            _ => image.frame(),
        };
        let Some(frame) = frame else {
            return Err(invalid_state_error("The image has no pixels"));
        };
        //         3. Let width be image.width and height be image.height.
        let width = u32::try_from(frame.width()).unwrap_or(0);
        let height = u32::try_from(frame.height()).unwrap_or(0);
        if width == 0 || height == 0 {
            return Err(invalid_state_error("The image has no natural dimensions"));
        }
        // NB: A frame of a canvas or an image is BGRA or RGBA, with its alpha premultiplied or not (Gfx::BitmapFormat
        //     and Gfx::AlphaType); the resource keeps its pixels as RGBA without premultiplied alpha, which copyTo()
        //     hands out.
        let bitmap_format = frame.bitmap_format_value();
        let source_is_bgr = matches!(bitmap_format, 1 | 2);
        let source_is_opaque = matches!(bitmap_format, 1 | 3);
        let premultiplied = frame.alpha_type_value() == 0;
        let bytes = tightly_packed_frame_bytes(&frame);
        let mut rgba = Vec::with_capacity(bytes.len());
        for pixel in bytes.chunks_exact(4) {
            let (red, green, blue) = if source_is_bgr {
                (pixel[2], pixel[1], pixel[0])
            } else {
                (pixel[0], pixel[1], pixel[2])
            };
            let alpha = if source_is_opaque { 255 } else { pixel[3] };
            let unpremultiply = |value: u8| {
                if !premultiplied || alpha == 0 || alpha == 255 {
                    return value;
                }
                ((u32::from(value) * 255 + u32::from(alpha) / 2) / u32::from(alpha)).min(255) as u8
            };
            rgba.extend_from_slice(&[unpremultiply(red), unpremultiply(green), unpremultiply(blue), alpha]);
        }
        drop(bytes);

        // Initialize Frame With Resource:
        // 1.-2. Let format be the VideoPixelFormat of resource.
        let mut format = if source_is_opaque {
            VideoPixelFormat::RGBX
        } else {
            VideoPixelFormat::RGBA
        };
        // 3.-4. Let validInit be the result of running the Validate VideoFrameInit algorithm with format, width and
        //       height. If validInit is false, throw a TypeError.
        if !validate_video_frame_init(&init, Some(format), width, height) {
            return Err(Exception::type_error("The VideoFrameInit is not valid for the image"));
        }
        // 6. If init.alpha is discard, assign format's equivalent opaque format to format.
        if init.alpha == AlphaOption::Discard {
            format = format.equivalent_opaque_format();
        }
        // 7. Assign format to [[format]]
        // 8. Assign codedWidth and codedHeight to frame's [[coded width]] and [[coded height]] respectively.
        // 11. Assign init.duration to frame's [[duration]].
        // 12. Assign init.timestamp to frame's [[timestamp]].
        // 13. If resource has a known VideoColorSpace, assign its value to [[color space]].
        let mut state = FrameState {
            resource: None,
            format: Some(format),
            coded_width: width,
            coded_height: height,
            visible_rect: PixelRect::coded(width, height),
            rotation: 0.0,
            flip: false,
            display_width: width,
            display_height: height,
            duration: init.duration,
            timestamp: init.timestamp.unwrap_or(0),
            color_space: SRGB_COLOR_SPACE,
            metadata: copy_metadata(init.metadata),
            image: None,
        };
        // 9. Let defaultVisibleRect be a new DOMRect constructed with «[ "x:" → 0, "y" → 0, "width" → codedWidth,
        //    "height" → codedHeight ]»
        // 10. Run the Initialize Visible Rect, Orientation, and Display Size algorithm with init, frame,
        //     defaultVisibleRect, defaultDisplayWidth, and defaultDisplayHeight.
        initialize_visible_rect_orientation_and_display_size(
            &init,
            &mut state,
            PixelRect::coded(width, height),
            0.0,
            false,
            width,
            height,
        )?;
        // 5. Assign a new reference for resource to frame's [[resource reference]].
        // NB: The frame of the image is what a canvas draws, unless the frame shows only part of it or drops its
        //     alpha.
        let keeps_image = state.visible_rect == PixelRect::coded(width, height)
            && state.rotation == 0.0
            && !state.flip
            && (source_is_opaque || init.alpha == AlphaOption::Keep);
        let resource = MediaResource {
            format,
            coded_width: width,
            coded_height: height,
            planes: vec![rgba.into_boxed_slice()],
            color_space: SRGB_COLOR_SPACE,
        };
        state.resource = Some(Rc::new(resource));
        state.image = if keeps_image {
            Some(frame)
        } else {
            Some(Self::oriented_image_frame(cx.realm(), &state)?)
        };

        // 6. Return frame.
        Ok(Self::from_state(state))
    }

    /// https://w3c.github.io/webcodecs/#videoframe-initialize-frame-from-other-frame
    fn initialize_frame_from_other_frame(
        realm: Gc<Realm>,
        init: &VideoFrameInit,
        other_frame: &FrameState,
    ) -> WebIdlResult<Self> {
        // 1. Let format be otherFrame.format.
        let mut format = other_frame.format;
        // 2. If init.alpha is discard, assign otherFrame.format's equivalent opaque format format.
        if init.alpha == AlphaOption::Discard {
            format = format.map(VideoPixelFormat::equivalent_opaque_format);
        }
        // 3. Let validInit be the result of running the Validate VideoFrameInit algorithm with format and otherFrame's
        //    [[coded width]] and [[coded height]].
        // 4. If validInit is false, throw a TypeError.
        if !validate_video_frame_init(init, format, other_frame.coded_width, other_frame.coded_height) {
            return Err(Exception::type_error("The VideoFrameInit is not valid for the frame"));
        }
        // 5.-6. Assign a new reference for the resource of otherFrame to frame's [[resource reference]].
        // 7. Assign the following attributes from otherFrame to frame: codedWidth, codedHeight, colorSpace.
        let mut state = other_frame.clone();
        // 8. Let defaultVisibleRect be the result of performing the getter steps for visibleRect on otherFrame.
        // 9. Let baseRotation and baseFlip be otherFrame's [[rotation]] and [[flip]], respectively.
        // 10. Let defaultDisplayWidth and defaultDisplayHeight be otherFrame's [[display width]] and
        //     [[display height]], respectively.
        // 11. Run the Initialize Visible Rect, Orientation, and Display Size algorithm with init, frame,
        //     defaultVisibleRect, baseRotation, baseFlip, defaultDisplayWidth, and defaultDisplayHeight.
        initialize_visible_rect_orientation_and_display_size(
            init,
            &mut state,
            other_frame.visible_rect,
            other_frame.rotation,
            other_frame.flip,
            other_frame.display_width,
            other_frame.display_height,
        )?;
        // 12. If duration exists in init, assign it to frame's [[duration]]. Otherwise, assign otherFrame.duration to
        //     frame's [[duration]].
        state.duration = init.duration.or(other_frame.duration);
        // 13. If timestamp exists in init, assign it to frame's [[timestamp]]. Otherwise, assign otherFrame's
        //     timestamp to frame's [[timestamp]].
        state.timestamp = init.timestamp.unwrap_or(other_frame.timestamp);
        // 14. Assign format to frame.[[format]].
        state.format = format;
        // 15. Assign the result of calling Copy VideoFrame metadata with init's metadata to frame.[[metadata]].
        state.metadata = copy_metadata(init.metadata);
        // NB: The frame that a canvas draws is that of the visible rectangle, which a new one shows differently.
        if format != other_frame.format {
            let resource = state.resource.take().expect("an open frame has a resource");
            state.resource = Some(Rc::new(MediaResource {
                format: format.unwrap_or(resource.format),
                coded_width: resource.coded_width,
                coded_height: resource.coded_height,
                planes: resource.planes.clone(),
                color_space: resource.color_space,
            }));
        }
        if format != other_frame.format
            || state.visible_rect != other_frame.visible_rect
            || state.rotation != other_frame.rotation
            || state.flip != other_frame.flip
        {
            state.image = Some(Self::oriented_image_frame(realm, &state)?);
        }
        Ok(Self::from_state(state))
    }

    // https://w3c.github.io/webcodecs/#dom-videoframe-videoframe-data-init
    pub(crate) fn construct_from_buffer(
        cx: &mut CallContext,
        data: AllowSharedBufferSource,
        init: VideoFrameBufferInit<'_>,
    ) -> WebIdlResult<Self> {
        // 1. If init is not a valid VideoFrameBufferInit, throw a TypeError.
        if !is_valid_video_frame_buffer_init(&init) {
            return Err(Exception::type_error("The VideoFrameBufferInit is not valid"));
        }
        // 2. Let defaultRect be «[ "x:" → 0, "y" → 0, "width" → init.codedWidth, "height" → init.codedHeight ]».
        let default_rect = PixelRect::coded(init.coded_width, init.coded_height);
        // 3.-4. Let overrideRect be init.visibleRect, if it exists.
        let override_rect = init.visible_rect.as_ref().map(PixelRect::from_init);
        // 5.-6. Let parsedRect be the result of running the Parse Visible Rect algorithm with defaultRect,
        //       overrideRect, init.codedWidth, init.codedHeight, and init.format.
        let parsed_rect = parse_visible_rect(
            default_rect,
            override_rect,
            init.coded_width,
            init.coded_height,
            Some(init.format),
        )?;
        // 7.-10. Let combinedLayout be the result of running the Compute Layout and Allocation Size algorithm with
        //        the coded rectangle, init.format, and init.layout.
        let combined_layout = compute_layout_and_allocation_size(default_rect, init.format, init.layout.as_deref())?;
        // 11. If data.byteLength is less than combinedLayout's allocationSize, throw a TypeError.
        if byte_length(&BufferSource::from(data)) < combined_layout.allocation_size as usize {
            return Err(Exception::type_error("The data is smaller than the frame"));
        }
        // 12.-13. If init.transfer holds a buffer twice or a detached one, throw a DataCloneError DOMException.
        // 15. Let resource be a new media resource containing a copy of data.
        // 16. For each transferable in init.transfer, perform DetachArrayBuffer on transferable.
        let bytes = take_chunk_data(cx.vm(), data, &init.transfer)?;
        //     Use visibleRect and layout to determine where in data the pixels for each plane reside. The User Agent
        //     MAY use visibleRect to copy only the visible rectangle. It MAY also reposition the visible rectangle
        //     within resource.
        // NB: The resource holds only the visible rectangle, at (0, 0), as browsers do.
        let visible_rect = PixelRect {
            x: parsed_rect.x.trunc(),
            y: parsed_rect.y.trunc(),
            width: parsed_rect.width.trunc(),
            height: parsed_rect.height.trunc(),
        };
        if visible_rect.width < 1.0 || visible_rect.height < 1.0 {
            return Err(Exception::type_error("The visible rectangle is empty"));
        }
        let mut resource = MediaResource {
            format: init.format,
            coded_width: visible_rect.width as u32,
            coded_height: visible_rect.height as u32,
            planes: Vec::new(),
            color_space: VideoColorSpaceInit::default(),
        };
        let planes = init.format.planes();
        for (plane_index, layout) in combined_layout.computed_layouts.iter().enumerate() {
            let plane_format = planes[plane_index];
            let stride = resource.stride(plane_index);
            let rows = resource.rows(plane_index);
            let top = visible_rect.y as usize / plane_format.sample_height as usize;
            let left_bytes =
                visible_rect.x as usize / plane_format.sample_width as usize * plane_format.sample_bytes as usize;
            let mut plane = vec![0_u8; stride * rows];
            for row in 0..rows {
                let from =
                    layout.destination_offset as usize + (top + row) * layout.destination_stride as usize + left_bytes;
                if let Some(source_row) = bytes.get(from..from + stride) {
                    plane[row * stride..(row + 1) * stride].copy_from_slice(source_row);
                }
            }
            // NB: The fourth byte of an RGBX or BGRX pixel is not alpha; the frame holds it as opaque, as browsers
            //     hand it out.
            if init.format.is_rgb() && init.format.is_opaque() {
                for pixel in plane.chunks_exact_mut(4) {
                    pixel[3] = 255;
                }
            }
            resource.planes.push(plane.into_boxed_slice());
        }

        // 17.-20. Let resourceCodedWidth, resourceCodedHeight, resourceVisibleLeft and resourceVisibleTop be the coded
        //         size and the visible offset of resource.
        // 21. Let frame be a new VideoFrame object initialized as follows:
        //     1. Assign resourceCodedWidth, resourceCodedHeight, resourceVisibleLeft, and resourceVisibleTop to
        //        [[coded width]], [[coded height]], [[visible left]], and [[visible top]] respectively.
        //     2.-3. Assign the truncated width and height of init.visibleRect, or the coded size, to [[visible width]]
        //           and [[visible height]].
        let visible_rect = PixelRect::coded(resource.coded_width, resource.coded_height);
        //     4. Assign the result of running the Parse Rotation algorithm, with init.rotation, to [[rotation]].
        let rotation = parse_rotation(init.rotation);
        //     5. Assign init.flip to [[flip]].
        //     6.-7. Assign init.displayWidth and init.displayHeight, or the visible size, swapped for a rotation of 90
        //           or 270, to [[display width]] and [[display height]].
        let (display_width, display_height) = match (init.display_width, init.display_height) {
            (Some(display_width), Some(display_height)) => (display_width, display_height),
            _ if rotation == 0.0 || rotation == 180.0 => (visible_rect.width as u32, visible_rect.height as u32),
            _ => (visible_rect.height as u32, visible_rect.width as u32),
        };
        //     8. Assign init's timestamp and duration to [[timestamp]] and [[duration]] respectively.
        //     9.-12. Assign init.format to [[format]], and the result of running the Pick Color Space algorithm, with
        //            init.colorSpace and [[format]], to [[color space]].
        //     13. Assign the result of calling Copy VideoFrame metadata with init's metadata to frame.[[metadata]].
        let color_space = pick_color_space(init.color_space, init.format);
        resource.color_space = color_space;
        let mut state = FrameState {
            resource: Some(Rc::new(resource)),
            format: Some(init.format),
            coded_width: visible_rect.width as u32,
            coded_height: visible_rect.height as u32,
            visible_rect,
            rotation,
            flip: init.flip,
            display_width,
            display_height,
            duration: init.duration,
            timestamp: init.timestamp,
            color_space,
            metadata: copy_metadata(init.metadata),
            image: None,
        };
        state.image = Some(Self::oriented_image_frame(cx.realm(), &state)?);
        // 22. Return frame.
        Ok(Self::from_state(state))
    }

    /// What an encoder takes of an open frame: the pixels of its visible rectangle as blue, green, red and alpha bytes,
    /// in rows `width * 4` bytes apart, with its width, height, timestamp and duration.
    pub(crate) fn encoder_input(&self) -> Option<(Vec<u8>, u32, u32, i64, Option<u64>)> {
        let state = self.state.borrow();
        let resource = state.resource.as_ref()?;
        let rect = state.visible_rect;
        let pixels = resource.rgb_pixels(rect, true, true);
        Some((pixels, rect.width as u32, rect.height as u32, state.timestamp, state.duration))
    }

    pub(crate) fn is_closed(&self) -> bool {
        self.state.borrow().resource.is_none()
    }

    /// [[display width]] and [[display height]], as a canvas sizes the frame.
    pub(crate) fn display_size(&self) -> (i32, i32) {
        let state = self.state.borrow();
        (
            i32::try_from(state.display_width).unwrap_or(i32::MAX),
            i32::try_from(state.display_height).unwrap_or(i32::MAX),
        )
    }

    /// The frame of sRGB pixels of the visible rectangle that a canvas draws, unless the frame is closed.
    pub(crate) fn image_frame(&self) -> Option<ImageFrameHandle> {
        self.state.borrow().image.clone()
    }

    // https://w3c.github.io/webcodecs/#dom-videoframe-format
    pub(crate) fn format(&self, _: &mut CallContext) -> WebIdlResult<Option<VideoPixelFormat>> {
        Ok(self.state.borrow().format)
    }

    // https://w3c.github.io/webcodecs/#dom-videoframe-codedwidth
    pub(crate) fn coded_width(&self, _: &mut CallContext) -> WebIdlResult<u32> {
        Ok(self.state.borrow().coded_width)
    }

    // https://w3c.github.io/webcodecs/#dom-videoframe-codedheight
    pub(crate) fn coded_height(&self, _: &mut CallContext) -> WebIdlResult<u32> {
        Ok(self.state.borrow().coded_height)
    }

    // https://w3c.github.io/webcodecs/#dom-videoframe-codedrect
    pub(crate) fn coded_rect(&self, cx: &mut CallContext) -> WebIdlResult<Option<Ref<DOMRectReadOnly>>> {
        let state = self.state.borrow().clone();
        // 1. If [[Detached]] is true, return null.
        if state.resource.is_none() {
            return Ok(None);
        }
        // 2. Let rect be a new DOMRectReadOnly at (0, 0) with [[coded width]] and [[coded height]].
        // 3. Return rect.
        let (width, height) = (f64::from(state.coded_width), f64::from(state.coded_height));
        Ok(Some(allocate(cx.vm(), |_| {
            DOMRectReadOnly::new(0.0, 0.0, width, height)
        })))
    }

    // https://w3c.github.io/webcodecs/#dom-videoframe-visiblerect
    pub(crate) fn visible_rect(&self, cx: &mut CallContext) -> WebIdlResult<Option<Ref<DOMRectReadOnly>>> {
        let state = self.state.borrow().clone();
        // 1. If [[Detached]] is true, return null.
        if state.resource.is_none() {
            return Ok(None);
        }
        // 2. Let rect be a new DOMRectReadOnly of [[visible left]], [[visible top]], [[visible width]], and
        //    [[visible height]].
        // 3. Return rect.
        let rect = state.visible_rect;
        Ok(Some(allocate(cx.vm(), |_| {
            DOMRectReadOnly::new(rect.x, rect.y, rect.width, rect.height)
        })))
    }

    // https://w3c.github.io/webcodecs/#dom-videoframe-rotation
    pub(crate) fn rotation(&self, _: &mut CallContext) -> WebIdlResult<f64> {
        Ok(self.state.borrow().rotation)
    }

    // https://w3c.github.io/webcodecs/#dom-videoframe-flip
    pub(crate) fn flip(&self, _: &mut CallContext) -> WebIdlResult<bool> {
        Ok(self.state.borrow().flip)
    }

    // https://w3c.github.io/webcodecs/#dom-videoframe-displaywidth
    pub(crate) fn display_width(&self, _: &mut CallContext) -> WebIdlResult<u32> {
        Ok(self.state.borrow().display_width)
    }

    // https://w3c.github.io/webcodecs/#dom-videoframe-displayheight
    pub(crate) fn display_height(&self, _: &mut CallContext) -> WebIdlResult<u32> {
        Ok(self.state.borrow().display_height)
    }

    // https://w3c.github.io/webcodecs/#dom-videoframe-duration
    pub(crate) fn duration(&self, _: &mut CallContext) -> WebIdlResult<Option<u64>> {
        Ok(self.state.borrow().duration)
    }

    // https://w3c.github.io/webcodecs/#dom-videoframe-timestamp
    pub(crate) fn timestamp(&self, _: &mut CallContext) -> WebIdlResult<i64> {
        Ok(self.state.borrow().timestamp)
    }

    // https://w3c.github.io/webcodecs/#dom-videoframe-colorspace
    pub(crate) fn color_space(&self, cx: &mut CallContext) -> WebIdlResult<Ref<VideoColorSpace>> {
        // The colorSpace getter steps are to return [[color space]].
        if let Some(color_space) = *self.color_space.borrow() {
            return Ok(color_space);
        }
        let init = self.state.borrow().color_space;
        let color_space = allocate(cx.vm(), |_| VideoColorSpace::from_init(init));
        *self.color_space.borrow_mut(cx.vm()) = Some(color_space);
        Ok(color_space)
    }

    // https://w3c.github.io/webcodecs/#dom-videoframe-metadata
    pub(crate) fn metadata(&self, _: &mut CallContext) -> WebIdlResult<VideoFrameMetadata> {
        // 1. If [[Detached]] is true, throw an InvalidStateError DOMException.
        // 2. Return the result of calling Copy VideoFrame metadata with [[metadata]].
        Ok(copy_metadata(Some(self.open_state()?.metadata)))
    }

    /// https://w3c.github.io/webcodecs/#videoframe-parse-videoframecopytooptions
    fn parse_copy_to_options(
        state: &FrameState,
        options: &VideoFrameCopyToOptions,
    ) -> WebIdlResult<(CombinedBufferLayout, PixelRect, VideoPixelFormat)> {
        // 1. Let defaultRect be the result of performing the getter steps for visibleRect.
        // 2.-3. Let overrideRect be options.rect, if it exists.
        // 4.-5. Let parsedRect be the result of running the Parse Visible Rect algorithm with defaultRect,
        //       overrideRect, [[coded width]], [[coded height]], and [[format]].
        let parsed_rect = parse_visible_rect(
            state.visible_rect,
            options.rect.as_ref().map(PixelRect::from_init),
            state.coded_width,
            state.coded_height,
            state.format,
        )?;
        // 6.-7. Let optLayout be options.layout, if it exists.
        // 8.-10. Let format be [[format]], or options.format if it is one of RGBA, RGBX, BGRA and BGRX; otherwise
        //        return NotSupportedError.
        let format = match options.format {
            None => state
                .format
                .ok_or_else(|| not_supported_error("The frame has no recognized format"))?,
            Some(format) if format.is_rgb() => format,
            Some(_) => return Err(not_supported_error("A frame can only be converted to an RGB format")),
        };
        // 11. Let combinedLayout be the result of running the Compute Layout and Allocation Size algorithm with
        //     parsedRect, format, and optLayout.
        // 12. Return combinedLayout.
        let combined_layout = compute_layout_and_allocation_size(parsed_rect, format, options.layout.as_deref())?;
        Ok((combined_layout, parsed_rect, format))
    }

    // https://w3c.github.io/webcodecs/#dom-videoframe-allocationsize
    pub(crate) fn allocation_size(&self, _: &mut CallContext, options: VideoFrameCopyToOptions) -> WebIdlResult<u32> {
        // 1. If [[Detached]] is true, throw an InvalidStateError DOMException.
        let state = self.open_state()?;
        // 2. If [[format]] is null and options.format does not exist, throw a NotSupportedError DOMException.
        if state.format.is_none() && options.format.is_none() {
            return Err(not_supported_error("The frame has no recognized format"));
        }
        // 3.-4. Let combinedLayout be the result of running the Parse VideoFrameCopyToOptions algorithm with options.
        let (combined_layout, _, _) = Self::parse_copy_to_options(&state, &options)?;
        // 5. Return combinedLayout's allocationSize.
        Ok(combined_layout.allocation_size)
    }

    // https://w3c.github.io/webcodecs/#dom-videoframe-copyto
    pub(crate) fn copy_to(
        &self,
        cx: &mut CallContext,
        destination: AllowSharedBufferSource,
        options: VideoFrameCopyToOptions,
    ) -> WebIdlResult<WebIdlPromise> {
        match self.copy_planes_to(cx, destination, &options) {
            Ok(plane_layouts) => {
                // 10.5. Queue a task to resolve p with planeLayouts.
                // NB: The planes are copied before copyTo() returns, so the promise is resolved at once.
                let layouts = sequence_to_js(cx, plane_layouts, |layout| layout.to_js(cx))?;
                Ok(create_resolved_promise(cx.vm(), cx.realm(), layouts))
            }
            Err(exception) => Ok(create_rejected_promise_from_exception(cx.vm(), cx.realm(), exception)),
        }
    }

    /// The steps of copyTo() up to resolving its promise, which return the layouts of the planes or the reason to
    /// reject the promise with.
    fn copy_planes_to(
        &self,
        _: &CallContext,
        destination: AllowSharedBufferSource,
        options: &VideoFrameCopyToOptions,
    ) -> WebIdlResult<Vec<PlaneLayout>> {
        // 1. If [[Detached]] is true, return a promise rejected with a InvalidStateError DOMException.
        let state = self.open_state()?;
        // 2. If [[format]] is null and options.format does not exist, return a promise rejected with a
        //    NotSupportedError DOMException.
        if state.format.is_none() && options.format.is_none() {
            return Err(not_supported_error("The frame has no recognized format"));
        }
        // 3.-4. Let combinedLayout be the result of running the Parse VideoFrameCopyToOptions algorithm with options.
        let (combined_layout, parsed_rect, format) = Self::parse_copy_to_options(&state, options)?;
        // 5. If destination.byteLength is less than combinedLayout's allocationSize, return a promise rejected with a
        //    TypeError.
        let destination = BufferSource::from(destination);
        if byte_length(&destination) < combined_layout.allocation_size as usize {
            return Err(Exception::type_error("The destination is smaller than the frame"));
        }
        let resource = state.resource.as_ref().expect("an open frame has a resource");

        // 6. If options.format is equal to one of RGBA, RGBX, BGRA, BGRX then copy the result of running the Convert to
        //    RGB frame algorithm with this, options.format, and options.colorSpace.
        let converted;
        let (source_planes, source_strides, starts_at_rect): (Vec<&[u8]>, Vec<usize>, bool) =
            if options.format.is_some() {
                let mut pixels = resource.rgb_pixels(parsed_rect, format.is_bgr(), format.is_opaque());
                // Convert to RGB frame: the pixels are converted into the color space that the Convert
                // PredefinedColorSpace to VideoColorSpace algorithm gives for options.colorSpace.
                if options.color_space == Some(PredefinedColorSpace::DisplayP3) {
                    for pixel in pixels.chunks_exact_mut(4) {
                        let (red_index, blue_index) = if format.is_bgr() { (2, 0) } else { (0, 2) };
                        let (red, green, blue) = srgb_to_display_p3(pixel[red_index], pixel[1], pixel[blue_index]);
                        pixel[red_index] = red;
                        pixel[1] = green;
                        pixel[blue_index] = blue;
                    }
                }
                converted = pixels;
                (vec![&converted[..]], vec![parsed_rect.width as usize * 4], true)
            } else {
                (
                    resource.planes.iter().map(|plane| &plane[..]).collect(),
                    (0..resource.planes.len()).map(|index| resource.stride(index)).collect(),
                    false,
                )
            };

        // 7.-10. For each plane, copy its rows of the rectangle to destination, and note its layout.
        let extent = destination.extent();
        let mut plane_layouts = Vec::with_capacity(combined_layout.computed_layouts.len());
        for (plane_index, computed_layout) in combined_layout.computed_layouts.iter().enumerate() {
            let source = source_planes[plane_index];
            // 1. Let sourceStride be the stride of the plane in resource as identified by planeIndex.
            let source_stride = source_strides[plane_index];
            // 3.-4. Let sourceOffset be sourceTop * sourceStride + sourceLeftBytes.
            let mut source_offset = if starts_at_rect {
                0
            } else {
                computed_layout.source_top as usize * source_stride + computed_layout.source_left_bytes as usize
            };
            // 5. Let destinationOffset be computedLayout's destinationOffset.
            let mut destination_offset = computed_layout.destination_offset as usize;
            // 6. Let rowBytes be computedLayout's sourceWidthBytes.
            let row_bytes = computed_layout.source_width_bytes as usize;
            // 7. Let layout be a new PlaneLayout, with offset set to destinationOffset and stride set to rowBytes.
            let layout = PlaneLayout {
                offset: computed_layout.destination_offset,
                // NB: The stride is that of the destination, which browsers and the tests of the layout give.
                stride: computed_layout.destination_stride,
            };
            // 8.-9. For each row of the plane:
            for _ in 0..computed_layout.source_height {
                // 1. Copy rowBytes bytes from resource starting at sourceOffset to destination starting at
                //    destinationOffset.
                let available = source.len().saturating_sub(source_offset).min(row_bytes);
                if available > 0 {
                    // SAFETY: The destination is attached and holds allocationSize bytes from its byte offset, which
                    //         every row lies within; nothing runs script or allocates meanwhile.
                    unsafe {
                        let target = extent
                            .buffer
                            .with_data_block(|data_block| data_block.data_at(extent.byte_offset + destination_offset));
                        core::ptr::copy_nonoverlapping(source[source_offset..].as_ptr(), target, available);
                    }
                }
                // 2. Increment sourceOffset by sourceStride.
                source_offset += source_stride;
                // 3. Increment destinationOffset by computedLayout's destinationStride.
                destination_offset += computed_layout.destination_stride as usize;
            }
            // 11. Append layout to planeLayouts.
            plane_layouts.push(layout);
        }
        Ok(plane_layouts)
    }

    // https://w3c.github.io/webcodecs/#dom-videoframe-clone
    pub(crate) fn clone(&self, cx: &mut CallContext) -> WebIdlResult<Ref<VideoFrame>> {
        // 1. If the value of frame's [[Detached]] internal slot is true, throw an InvalidStateError DOMException.
        let state = self.open_state()?;
        // 2. Return the result of running the Clone VideoFrame algorithm with this.
        Ok(allocate(cx.vm(), |_| Self::from_state(state)))
    }

    // https://w3c.github.io/webcodecs/#dom-videoframe-close
    pub(crate) fn close(&self, cx: &mut CallContext) -> WebIdlResult<()> {
        // When invoked, run the Close VideoFrame algorithm with this.
        self.close_frame();
        // NB: A closed frame has no color space, as browsers give it.
        self.state.borrow_mut().color_space = VideoColorSpaceInit::default();
        *self.color_space.borrow_mut(cx.vm()) = None;
        Ok(())
    }

    /// https://w3c.github.io/webcodecs/#close-videoframe
    fn close_frame(&self) {
        let mut state = self.state.borrow_mut();
        // 1. Assign null to frame's [[resource reference]].
        // 2. Assign true to frame's [[Detached]].
        state.resource = None;
        self.detached.set(true);
        state.image = None;
        // 3. Assign null to frame's format.
        state.format = None;
        // 4. Assign 0 to frame's [[coded width]], [[coded height]], [[visible left]], [[visible top]],
        //    [[visible width]], [[visible height]], [[rotation]], [[display width]], and [[display height]].
        state.coded_width = 0;
        state.coded_height = 0;
        state.visible_rect = PixelRect::default();
        state.rotation = 0.0;
        state.display_width = 0;
        state.display_height = 0;
        // 5. Assign false to frame's [[flip]].
        state.flip = false;
        // 6. Assign a new VideoFrameMetadata to frame.[[metadata]].
    }
}

impl FrameState {
    /// The internal slots of an open frame and the pixels of its resource, as it is serialized or transferred.
    fn encode(&self) -> Vec<u8> {
        let resource = self.resource.as_ref().expect("an open frame has a resource");
        let mut writer = ByteWriter::default();
        let format_index = |format: VideoPixelFormat| {
            PIXEL_FORMATS
                .iter()
                .position(|member| *member == format)
                .map_or(255, |index| index as u8)
        };
        writer.u8(self.format.map_or(255, format_index));
        writer.u32(self.coded_width);
        writer.u32(self.coded_height);
        for value in [
            self.visible_rect.x,
            self.visible_rect.y,
            self.visible_rect.width,
            self.visible_rect.height,
        ] {
            writer.f64(value);
        }
        writer.f64(self.rotation);
        writer.u8(u8::from(self.flip));
        writer.u32(self.display_width);
        writer.u32(self.display_height);
        writer.u8(u8::from(self.duration.is_some()));
        writer.u64(self.duration.unwrap_or(0));
        writer.i64(self.timestamp);
        self.color_space.encode().into_iter().for_each(|byte| writer.u8(byte));
        writer.u8(format_index(resource.format));
        writer.u32(resource.coded_width);
        writer.u32(resource.coded_height);
        resource
            .color_space
            .encode()
            .into_iter()
            .for_each(|byte| writer.u8(byte));
        writer.u32(resource.planes.len() as u32);
        for plane in &resource.planes {
            writer.bytes(plane);
        }
        writer.bytes
    }

    /// The internal slots that encode() gave the bytes for, without the frame that a canvas draws, or None for bytes
    /// that do not describe a frame.
    fn decode(bytes: &[u8]) -> Option<Self> {
        let mut reader = ByteReader::new(bytes);
        let format = match reader.u8()? {
            255 => None,
            index => Some(*PIXEL_FORMATS.get(usize::from(index))?),
        };
        let coded_width = reader.u32()?;
        let coded_height = reader.u32()?;
        let visible_rect = PixelRect {
            x: reader.f64()?,
            y: reader.f64()?,
            width: reader.f64()?,
            height: reader.f64()?,
        };
        let rotation = reader.f64()?;
        let flip = reader.u8()? != 0;
        let display_width = reader.u32()?;
        let display_height = reader.u32()?;
        let has_duration = reader.u8()? != 0;
        let duration = reader.u64()?;
        let timestamp = reader.i64()?;
        let color_space = VideoColorSpaceInit::decode(reader.four_bytes()?)?;
        let resource_format = *PIXEL_FORMATS.get(usize::from(reader.u8()?))?;
        let resource = MediaResource {
            format: resource_format,
            coded_width: reader.u32()?,
            coded_height: reader.u32()?,
            color_space: VideoColorSpaceInit::decode(reader.four_bytes()?)?,
            planes: Vec::new(),
        };
        let plane_count = reader.u32()? as usize;
        if plane_count != resource_format.planes().len() {
            return None;
        }
        let mut planes = Vec::with_capacity(plane_count);
        for plane_index in 0..plane_count {
            let plane = reader.bytes()?;
            // A plane holds every row of its samples, which the conversions read.
            if Some(plane.len()) != resource.stride(plane_index).checked_mul(resource.rows(plane_index)) {
                return None;
            }
            planes.push(Box::from(plane));
        }
        // The visible rectangle lies within the resource.
        if visible_rect.has_negative_or_non_finite_attribute()
            || visible_rect.width < 1.0
            || visible_rect.height < 1.0
            || visible_rect.x + visible_rect.width > f64::from(resource.coded_width)
            || visible_rect.y + visible_rect.height > f64::from(resource.coded_height)
            || ![0.0, 90.0, 180.0, 270.0].contains(&rotation)
            || display_width == 0
            || display_height == 0
        {
            return None;
        }
        Some(Self {
            resource: Some(Rc::new(MediaResource { planes, ..resource })),
            format,
            coded_width,
            coded_height,
            visible_rect,
            rotation,
            flip,
            display_width,
            display_height,
            duration: has_duration.then_some(duration),
            timestamp,
            color_space,
            metadata: VideoFrameMetadata::default(),
            image: None,
        })
    }
}

impl VideoFrame {
    /// A frame of the internal slots that FrameState::encode() gave the bytes for.
    fn from_encoded(cx: &CallContext, bytes: &[u8]) -> WebIdlResult<Self> {
        let mut state = FrameState::decode(bytes).ok_or_else(|| data_clone_error("The VideoFrame cannot be read"))?;
        state.image = Some(Self::oriented_image_frame(cx.realm(), &state)?);
        Ok(Self::from_state(state))
    }
}

impl Serializable for VideoFrame {
    /// https://w3c.github.io/webcodecs/#videoframe-transfer-serialization
    fn serialization_steps(
        &self,
        _: &mut CallContext,
        serialized: &mut SerializationWriter,
        for_storage: bool,
    ) -> WebIdlResult<()> {
        // 1. If value's [[Detached]] is true, throw a DataCloneError DOMException.
        if self.is_closed() {
            return Err(data_clone_error("A closed VideoFrame cannot be serialized"));
        }
        // 2. If forStorage is true, throw a DataCloneError.
        if for_storage {
            return Err(data_clone_error("A VideoFrame cannot be stored"));
        }
        // 3.-5. Assign a new reference to the resource of value to serialized.resource reference.
        // 6. For all remaining VideoFrame internal slots (excluding [[resource reference]]) in value, assign the value
        //    of each internal slot to a field in serialized with the same name as the internal slot.
        // NB: The resource is copied, since the serialized frame may be read in another process.
        serialized.write_bytes(&self.state.borrow().encode());
        Ok(())
    }

    /// https://w3c.github.io/webcodecs/#videoframe-transfer-serialization
    fn deserialization_steps(cx: &mut CallContext, serialized: &mut SerializationReader) -> WebIdlResult<Self> {
        // 1. If forStorage is true, throw a DataCloneError.
        // 2. Let resource be the media resource referenced by serialized.resource reference.
        // 3.-4. Assign a new reference to resource to value's [[resource reference]].
        // 5. For all remaining named fields in serialized, assign the value of each named field to the VideoFrame
        //    internal slot in value with the same name as the named field.
        let bytes = serialized.read_bytes()?;
        Self::from_encoded(cx, &bytes)
    }
}

impl Transferable for VideoFrame {
    fn detached(&self) -> &Cell<bool> {
        &self.detached
    }

    /// https://w3c.github.io/webcodecs/#videoframe-transfer-serialization
    fn transfer_steps(this: &Ref<Self>, _: &mut CallContext, data_holder: &mut TransferDataWriter) -> WebIdlResult<()> {
        // 1. If value's [[Detached]] is true, throw a DataCloneError DOMException.
        if this.is_closed() {
            return Err(data_clone_error("A closed VideoFrame cannot be transferred"));
        }
        // 2. For all VideoFrame internal slots in value, assign the value of each internal slot to a field in
        //    dataHolder with the same name as the internal slot.
        data_holder.write(&*this.state.borrow().encode());
        // 3. Run the Close VideoFrame algorithm with value.
        this.close_frame();
        Ok(())
    }

    /// https://w3c.github.io/webcodecs/#videoframe-transfer-serialization
    fn transfer_receiving_steps(cx: &mut CallContext, data_holder: &mut TransferDataReader) -> WebIdlResult<Ref<Self>> {
        // 1. For all named fields in dataHolder, assign the value of each named field to the VideoFrame internal slot
        //    in value with the same name as the named field.
        let bytes = data_holder.read_bytes()?;
        let frame = Self::from_encoded(cx, bytes)?;
        Ok(allocate(cx.vm(), |_| frame))
    }
}

unsafe extern "C" {
    /// Sets the Optional<Gfx::DecodedImageFrame> to a copy of the frame, which is lent for the call.
    fn web_canvas_2d_set_video_frame_copy(out_frame: *mut c_void, frame: *const c_void);
}

/// The VideoFrame whose cell C++ lends for the call.
///
/// # Safety
///
/// `cell` must be the live cell of a VideoFrame.
unsafe fn video_frame_from_abi<'a>(cell: *const c_void) -> &'a VideoFrame {
    // SAFETY: The caller passes a live cell of a VideoFrame.
    let object: Ref<VideoFrame> = unsafe { crate::bindings::interface::cell_from_abi(cell.cast_mut()) };
    // SAFETY: The caller keeps the cell alive for the call.
    unsafe { &*object.as_ptr() }
}

/// Whether the VideoFrame is closed, for createImageBitmap().
///
/// # Safety
///
/// `video_frame` must be the live cell of a VideoFrame.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn web_codecs_video_frame_is_closed(video_frame: *const c_void) -> bool {
    // SAFETY: The caller passes a live cell of a VideoFrame.
    unsafe { video_frame_from_abi(video_frame) }.is_closed()
}

/// Sets the Optional<Gfx::DecodedImageFrame> to a copy of the visible pixels of the VideoFrame, for createImageBitmap(),
/// and returns whether the frame has them, which a closed one does not.
///
/// # Safety
///
/// `video_frame` must be the live cell of a VideoFrame, and `out_frame` an Optional<Gfx::DecodedImageFrame>.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn web_codecs_video_frame_read_back(video_frame: *const c_void, out_frame: *mut c_void) -> bool {
    // SAFETY: The caller passes a live cell of a VideoFrame.
    let video_frame = unsafe { video_frame_from_abi(video_frame) };
    if video_frame.is_closed() {
        return false;
    }
    let Some(frame) = video_frame.image_frame() else {
        return false;
    };
    // SAFETY: The handle keeps the frame alive for the call, and the caller passes the optional.
    unsafe { web_canvas_2d_set_video_frame_copy(out_frame, frame.as_raw()) };
    true
}

/// Writes the display size of the VideoFrame, for createImageBitmap().
///
/// # Safety
///
/// `video_frame` must be the live cell of a VideoFrame, and `width` and `height` writable.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn web_codecs_video_frame_display_size(
    video_frame: *const c_void,
    width: *mut i32,
    height: *mut i32,
) {
    // SAFETY: The caller passes a live cell of a VideoFrame.
    let (display_width, display_height) = unsafe { video_frame_from_abi(video_frame) }.display_size();
    // SAFETY: The caller passes writable integers.
    unsafe {
        *width = display_width;
        *height = display_height;
    }
}
