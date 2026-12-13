/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! The state that CanvasRenderingContext2D and OffscreenCanvasRenderingContext2D share: the drawing state, the current
//! default path, and the backing storage, which is a context in the Compositor that the context records commands for.

use core::cell::{Cell, Ref as CellRef, RefCell, RefMut};
use core::marker::PhantomData;
use core::ops::Deref;
use core::ptr::NonNull;

use ak::Utf16String;
use ak::math;
use libcompositing_rust::display_list::canvas_2d::{Compositing, Paint, Stroke};
use libcompositing_rust::display_list::canvas_2d_recorder::{AlphaType, ColorSpace, Recorder};
use libcompositing_rust::display_list::commands::{Canvas2DShadow, CanvasId};
use libgfx_rust::image_frame::ImageFrameHandle;
use libgfx_rust::path::Path;
use libgfx_rust::{AffineTransform, Color, CompositingAndBlendingOperator, FloatRect, IntRect, IntSize, WindingRule};
use libjs_rust::api::{DeferGc, ForeignCellSlot, Gc, GcRefCell, GcRefMut, Realm, Trace, Visitor, Vm};

use super::canvas::{Canvas, FontMetricsSource, FontSelection, ResolvedFont, StyleValue, parse_color};
use super::drawing_state::{CanvasColor, DrawingState, FillOrStrokeStyle};
use super::host::CompositorTransport;
use crate::bindings::interface::Wrappable;
use crate::html::canvas_rendering_context2d::CanvasDirection;
use crate::html::canvas_rendering_context2d_settings::CanvasRenderingContext2DSettings;
use crate::html::predefined_color_space::PredefinedColorSpace;

pub(crate) type CanvasRecorder = Recorder<CompositorTransport>;

/// What tells the two kinds of 2D context apart: the canvas that each draws for, an HTMLCanvasElement or an
/// OffscreenCanvas. Everything else they share.
pub(crate) trait CanvasKind: 'static {}

/// The kind of a CanvasRenderingContext2D.
pub(crate) struct OnScreen;
/// The kind of an OffscreenCanvasRenderingContext2D.
pub(crate) struct Offscreen;

impl CanvasKind for OnScreen {}
impl CanvasKind for Offscreen {}

/// The attributes and operations that CanvasRenderingContext2D and OffscreenCanvasRenderingContext2D share are
/// implemented once, for every `K`.
pub(crate) struct RenderingContext2D<K: CanvasKind> {
    state: ContextState,
    kind: PhantomData<K>,
}

impl<K: CanvasKind> RenderingContext2D<K> {
    pub(crate) fn new(_: &DeferGc<'_>, state: ContextState) -> Self {
        Self {
            state,
            kind: PhantomData,
        }
    }
}

impl<K: CanvasKind> Deref for RenderingContext2D<K> {
    type Target = ContextState;

    fn deref(&self) -> &ContextState {
        &self.state
    }
}

// SAFETY: The state holds every cell that a context can reach.
unsafe impl<K: CanvasKind> Trace for RenderingContext2D<K> {
    fn trace(&self, visitor: &mut Visitor) {
        self.state.trace(visitor);
    }
}

impl<K: CanvasKind> Wrappable for RenderingContext2D<K> {
    fn relevant_realm(&self) -> Option<Gc<Realm>> {
        self.state.canvas.relevant_realm()
    }

    const OWNS_EXTERNAL_MEMORY: bool = true;

    fn external_memory_size(&self) -> usize {
        self.state.external_memory_size()
    }
}

/// The backing storage of a context: the recorder of the commands of its context in the Compositor. Dropping it
/// destroys that context.
struct BackingStorage {
    recorder: CanvasRecorder,
}

impl Drop for BackingStorage {
    fn drop(&mut self) {
        // Flush the shared stream before destroying the context: it may still hold commands targeting this canvas, and
        // DrawCanvas commands from other canvases referencing it, which must replay while it is alive.
        self.recorder.flush();
        self.recorder.destroy_context();
    }
}

mod local_draw;

/// A readback of the pixels of a rectangle of the canvas.
#[derive(Clone)]
struct CachedReadback {
    pixels: ImageFrameHandle,
    rect: IntRect,
    alpha_type: AlphaType,
    color_space: ColorSpace,
    /// The round trips to the Compositor for readbacks since the canvas last changed, this one included.
    round_trips: u32,
}

/// A copy of the pixels of the rectangle out of a readback of unpremultiplied pixels that holds all of it, or None.
fn piece_of_readback(readback: &CachedReadback, rect: IntRect) -> Option<ImageFrameHandle> {
    let outer = readback.rect;
    let pixels = &readback.pixels;
    if readback.alpha_type != AlphaType::Unpremultiplied
        || !pixels.has_unpremultiplied_rgba8888_pixels()
        || pixels.width() != outer.width
        || pixels.height() != outer.height
        || rect.width <= 0
        || rect.height <= 0
        || rect.x < outer.x
        || rect.y < outer.y
        || i64::from(rect.x) + i64::from(rect.width) > i64::from(outer.x) + i64::from(outer.width)
        || i64::from(rect.y) + i64::from(rect.height) > i64::from(outer.y) + i64::from(outer.height)
    {
        return None;
    }
    let column = usize::try_from(rect.x - outer.x).ok()?;
    let row = usize::try_from(rect.y - outer.y).ok()?;
    let offset = row.checked_mul(pixels.pitch())?.checked_add(column.checked_mul(4)?)?;
    // SAFETY: The rectangle lies inside the readback, as checked above, so its rows are inside the pixels that the
    //         handle keeps mapped, and nothing changes a readback.
    unsafe {
        let first_row = NonNull::new_unchecked(pixels.pixels().as_ptr().add(offset));
        super::canvas::local_image_frame_from_pixels(first_row, pixels.pitch(), rect.width, rect.height, readback.color_space)
    }
}

/// A color that a context was given as a string. Context-independent simple colors store a resolved color. Other
/// colors store their parsed style value so they can be resolved against the current canvas context on every use. An
/// entry with neither is a parse failure.
struct ColorCacheEntry {
    input: Utf16String,
    parsed_value: Option<StyleValue>,
    resolved_color: Option<CanvasColor>,
}

const MAX_COLOR_CACHE_SIZE: usize = 8;
const MAX_COLOR_CACHE_INPUT_LENGTH: usize = 128;

/// What a context is created with.
pub(crate) struct ContextParameters {
    pub(crate) canvas: Canvas,
    pub(crate) context_attributes: CanvasRenderingContext2DSettings,
    pub(crate) size: IntSize,
}

#[derive(Trace)]
#[gc(crate = libjs_rust)]
pub(crate) struct ContextState {
    canvas_cell: ForeignCellSlot,
    #[gc(untraced)]
    canvas: Canvas,
    #[gc(untraced)]
    pub(crate) context_attributes: CanvasRenderingContext2DSettings,
    #[gc(untraced)]
    size: Cell<IntSize>,
    /// https://html.spec.whatwg.org/multipage/canvas.html#concept-canvas-origin-clean
    #[gc(untraced)]
    origin_clean: Cell<bool>,
    /// https://html.spec.whatwg.org/multipage/canvas.html#concept-canvas-context-lost
    #[gc(untraced)]
    context_lost: Cell<bool>,
    /// The drawing state stack, with the current drawing state last.
    states: GcRefCell<Vec<DrawingState>>,
    /// The current default path, in the coordinates of the current transformation matrix.
    #[gc(untraced)]
    path: RefCell<Path>,
    /// The matrix in whose coordinates the current default path is.
    ///
    /// NB: This is the current transformation matrix while that matrix is invertible. A path cannot be kept in the
    ///     coordinates of a matrix that is not invertible, so it stays in those of the last matrix that was.
    #[gc(untraced)]
    path_transform: Cell<AffineTransform>,
    #[gc(untraced)]
    backing_storage: RefCell<Option<BackingStorage>>,
    /// OPTIMIZATION: A readback requires a synchronous IPC to the Compositor, so its pixels are reused while no
    /// drawing command has changed them.
    #[gc(untraced)]
    cached_readback: RefCell<Option<CachedReadback>>,
    #[gc(untraced)]
    color_cache: RefCell<Vec<ColorCacheEntry>>,
    /// Whether the bitmap is transparent black, as that of a canvas with alpha is until it first draws and after it is
    /// reset.
    #[gc(untraced)]
    known_blank: Cell<bool>,
    /// The draws that blended images here since the canvas was last read, see local_draw.rs.
    #[gc(untraced)]
    local_draws_since_read: Cell<u32>,
}

fn empty_path() -> Path {
    Path::new()
}

/// The paint of a draw with the style in a context of the color space, with the image of a pattern added to the stream
/// of the recorder.
pub(crate) fn paint_of<'a>(
    recorder: &CanvasRecorder,
    style: &'a FillOrStrokeStyle,
    color_space: PredefinedColorSpace,
) -> Paint<'a> {
    match style {
        FillOrStrokeStyle::Color(color) => Paint::Color(color.in_color_space),
        // SAFETY: Nothing adds a stop to the gradient while the recorder records the paint.
        FillOrStrokeStyle::Gradient(gradient) => unsafe { gradient.paint_unguarded(color_space) },
        FillOrStrokeStyle::Pattern(pattern) => Paint::Pattern {
            image: pattern.image().map(|frame| recorder.add_image_frame(frame)),
            repetition: pattern.repetition(),
            transform: pattern.transform(),
        },
    }
}

impl ContextState {
    pub(crate) fn new(_: &DeferGc<'_>, parameters: ContextParameters) -> Self {
        let canvas_cell = ForeignCellSlot::empty();
        // SAFETY: The canvas is a live cell of the heap that the runtime allocates from.
        unsafe { canvas_cell.set(Some(parameters.canvas.cell)) };
        Self {
            canvas_cell,
            canvas: parameters.canvas,
            context_attributes: parameters.context_attributes,
            size: Cell::new(parameters.size),
            origin_clean: Cell::new(true),
            context_lost: Cell::new(false),
            states: GcRefCell::new(vec![DrawingState::default()]),
            path: RefCell::new(empty_path()),
            path_transform: Cell::new(AffineTransform::identity()),
            backing_storage: RefCell::new(None),
            cached_readback: RefCell::new(None),
            color_cache: RefCell::new(Vec::new()),
            known_blank: Cell::new(parameters.context_attributes.alpha),
            local_draws_since_read: Cell::new(0),
        }
    }

    /// The canvas, which the canvas attribute returns.
    pub(crate) fn canvas_handle(&self) -> Canvas {
        self.canvas
    }

    pub(crate) fn size(&self) -> IntSize {
        self.size.get()
    }

    /// https://html.spec.whatwg.org/multipage/canvas.html#concept-canvas-origin-clean
    pub(crate) fn origin_clean(&self) -> bool {
        self.origin_clean.get()
    }

    pub(crate) fn set_origin_clean(&self, origin_clean: bool) {
        self.origin_clean.set(origin_clean);
    }

    pub(crate) fn context_is_lost(&self) -> bool {
        self.context_lost.get()
    }

    pub(crate) fn set_context_lost(&self, context_lost: bool) {
        self.context_lost.set(context_lost);
    }

    /// The current drawing state, which nothing may change while the borrow lasts.
    pub(crate) fn drawing_state(&self) -> CellRef<'_, DrawingState> {
        CellRef::map(self.states.borrow(), |states| {
            states.last().expect("a context has a current drawing state")
        })
    }

    /// The current drawing state, to change it. Nothing may run script while the borrow lasts.
    pub(crate) fn drawing_state_mut<'a>(&'a self, vm: &'a Vm) -> GcRefMut<'a, DrawingState> {
        GcRefMut::map(self.states.borrow_mut(vm), |states| {
            states.last_mut().expect("a context has a current drawing state")
        })
    }

    /// https://html.spec.whatwg.org/multipage/canvas.html#dom-context-2d-save
    pub(crate) fn push_drawing_state(&self, vm: &Vm) {
        let mut states = self.states.borrow_mut(vm);
        let current = states.last().expect("a context has a current drawing state").clone();
        states.push(current);
    }

    /// https://html.spec.whatwg.org/multipage/canvas.html#dom-context-2d-restore
    pub(crate) fn pop_drawing_state(&self, vm: &Vm) -> bool {
        let mut states = self.states.borrow_mut(vm);
        if states.len() == 1 {
            return false;
        }
        states.pop();
        true
    }

    /// The current default path, which nothing may change while the borrow lasts.
    pub(crate) fn path(&self) -> CellRef<'_, Path> {
        self.path.borrow()
    }

    pub(crate) fn path_mut(&self) -> RefMut<'_, Path> {
        self.path.borrow_mut()
    }

    /// Empties the list of subpaths of the current default path.
    pub(crate) fn clear_path(&self) {
        self.path.replace(empty_path());
    }

    /// The matrix in whose coordinates the current default path is.
    pub(crate) fn path_transform(&self) -> AffineTransform {
        self.path_transform.get()
    }

    pub(crate) fn set_path_transform(&self, transform: AffineTransform) {
        self.path_transform.set(transform);
    }

    /// Transforms every point of the current default path.
    pub(crate) fn transform_path(&self, transform: AffineTransform) {
        let transformed = self.path.borrow().copy_transformed(transform.values);
        self.path.replace(transformed);
    }

    fn external_memory_size(&self) -> usize {
        // NB: LibGC asks while it sweeps, when nothing borrows these mutably.
        let mut size = self
            .cached_readback
            .try_borrow()
            .ok()
            .and_then(|readback| readback.as_ref().map(|readback| readback.pixels.size_in_bytes()))
            .unwrap_or(0);
        let has_backing_storage = self
            .backing_storage
            .try_borrow()
            .is_ok_and(|backing_storage| backing_storage.is_some());
        if !has_backing_storage {
            return size;
        }
        let surface_size = self.size.get();
        if surface_size.width <= 0 || surface_size.height <= 0 {
            return size;
        }
        let pixel_size = usize::try_from(surface_size.width)
            .ok()
            .zip(usize::try_from(surface_size.height).ok())
            .and_then(|(width, height)| width.checked_mul(height))
            .and_then(|pixels| pixels.checked_mul(4));
        let Some(pixel_size) = pixel_size else {
            return usize::MAX;
        };
        size = size.saturating_add(pixel_size);
        size
    }

    /// https://html.spec.whatwg.org/multipage/canvas.html#concept-canvas-alpha
    pub(crate) fn clear_color(&self) -> Color {
        if self.context_attributes.alpha {
            Color::TRANSPARENT
        } else {
            Color::from_rgb(0, 0, 0)
        }
    }

    pub(crate) fn has_backing_storage(&self) -> bool {
        self.backing_storage.borrow().is_some()
    }

    fn ensure_remote_canvas_context(&self) -> bool {
        if self.has_backing_storage() {
            return true;
        }
        let Some(transport) = self.canvas.create_transport() else {
            return false;
        };
        // FIXME: implement context attribute .color_type
        // FIXME: implement context attribute .desynchronized
        let recorder = Recorder::new(transport);
        if !recorder.create_context(
            self.size.get(),
            self.context_attributes.alpha,
            self.context_attributes.will_read_frequently,
            self.context_attributes.color_space.into(),
        ) {
            return false;
        }
        self.backing_storage.replace(Some(BackingStorage { recorder }));
        true
    }

    /// Whether the canvas draws into a journal while its page waits for a Compositor.
    pub(crate) fn has_pending_backing_storage(&self) -> bool {
        self.backing_storage
            .borrow()
            .as_ref()
            .is_some_and(|backing_storage| backing_storage.recorder.transport().is_pending())
    }

    /// Gives a canvas that drew into a journal its context in the Compositor, once the page has one, and replays the
    /// journal there. Returns whether it did.
    pub(crate) fn connect_pending_backing_storage(&self) -> bool {
        if !self.has_pending_backing_storage() {
            return false;
        }
        let Some(transport) = self.canvas.create_transport() else {
            return false;
        };
        if transport.is_pending() {
            return false;
        }
        let journal = {
            let backing_storage = self.backing_storage.borrow();
            backing_storage
                .as_ref()
                .and_then(|backing_storage| backing_storage.recorder.transport().take_journal())
        };
        let Some(journal) = journal else {
            return false;
        };
        let (size, alpha, will_read_frequently, color_space) = journal.parameters().unwrap_or((
            self.size.get(),
            self.context_attributes.alpha,
            self.context_attributes.will_read_frequently,
            self.context_attributes.color_space.into(),
        ));
        let recorder = Recorder::new(transport);
        if !recorder.create_context(size, alpha, will_read_frequently, color_space) {
            // NB: The journal is spent; the canvas starts over with a new context at its next draw.
            self.backing_storage.replace(None);
            return false;
        }
        journal.replay_into(recorder.transport());
        recorder.transport().keep_journal(journal);
        self.cached_readback.replace(None);
        self.backing_storage.replace(Some(BackingStorage { recorder }));
        self.canvas.did_create_backing_storage();
        self.canvas.did_change_content();
        true
    }

    /// Takes a canvas whose Compositor went away back to the journal it still keeps from before its page had one, so
    /// that it is replayed into the next Compositor and the canvas loses nothing. Returns whether it did.
    pub(crate) fn return_to_kept_journal(&self) -> bool {
        let journal = {
            let backing_storage = self.backing_storage.borrow();
            backing_storage
                .as_ref()
                .and_then(|backing_storage| backing_storage.recorder.transport().take_kept_journal())
        };
        let Some(journal) = journal else {
            return false;
        };
        let parameters = journal.parameters();
        let recorder = Recorder::new(CompositorTransport::pending_with_journal(journal));
        if let Some((size, alpha, will_read_frequently, color_space)) = parameters
            && !recorder.create_context(size, alpha, will_read_frequently, color_space)
        {
            return false;
        }
        self.cached_readback.replace(None);
        self.backing_storage.replace(Some(BackingStorage { recorder }));
        true
    }

    pub(crate) fn ensure_backing_storage(&self) {
        let size = self.size.get();
        if self.has_backing_storage() || size.width <= 0 || size.height <= 0 {
            return;
        }
        if !self.ensure_remote_canvas_context() {
            return;
        }
        self.canvas.did_create_backing_storage();
    }

    pub(crate) fn discard_backing_storage(&self) {
        self.cached_readback.replace(None);
        // NB: The next backing storage starts transparent black, or opaque black without alpha.
        self.known_blank.set(self.context_attributes.alpha);
        let backing_storage = self.backing_storage.take();
        drop(backing_storage);
    }

    /// Readies the recorder of the canvas to record, which it is unless the context is lost or the canvas has no
    /// backing storage. As the steps of a draw call it before each command they record.
    pub(crate) fn recorder_is_ready(&self) -> bool {
        if self.context_lost.get() {
            return false;
        }
        self.ensure_backing_storage();
        self.connect_pending_backing_storage();
        let backing_storage = self.backing_storage.borrow();
        let Some(backing_storage) = backing_storage.as_ref() else {
            return false;
        };
        backing_storage.recorder.prepare_to_record();
        true
    }

    /// Records with the recorder, which the caller has readied.
    pub(crate) fn record<R>(&self, record: impl FnOnce(&mut CanvasRecorder) -> R) -> R {
        let mut backing_storage = self.backing_storage.borrow_mut();
        let backing_storage = backing_storage
            .as_mut()
            .expect("the canvas has backing storage while the recorder is ready");
        record(&mut backing_storage.recorder)
    }

    /// Readies the recorder and records with it, unless the canvas cannot draw.
    pub(crate) fn record_if_ready(&self, record: impl FnOnce(&mut CanvasRecorder)) -> bool {
        if !self.recorder_is_ready() {
            return false;
        }
        self.record(record);
        true
    }

    pub(crate) fn did_draw(&self) {
        self.cached_readback.replace(None);
        self.known_blank.set(false);
        // FIXME: Make use of the rectangle that changed to reduce the invalidated area when possible.
        self.canvas.did_change_content();
    }

    /// The pixels of the rectangle of the canvas, read back from the Compositor and converted to the color space.
    /// Unpremultiplied pixels come back as RGBA8888, and premultiplied pixels as BGRA8888.
    pub(crate) fn read_pixels(
        &self,
        rect: IntRect,
        alpha_type: AlphaType,
        color_space: ColorSpace,
    ) -> Option<ImageFrameHandle> {
        self.local_draws_since_read.set(0);
        // NB: Pixels the canvas knows need no Compositor, not even one that the page is still waiting for.
        if let Some(readback) = self.cached_readback.borrow().as_ref()
            && readback.alpha_type == alpha_type
            && readback.color_space == color_space
            && self.has_backing_storage()
        {
            if readback.rect == rect {
                return Some(readback.pixels.clone());
            }
            if let Some(piece) = piece_of_readback(readback, rect) {
                return Some(piece);
            }
        }
        // What the canvas drew before its page had a Compositor waits in a journal, which has no pixels to read.
        if self.has_pending_backing_storage() {
            self.canvas.wait_for_compositor();
        }
        self.connect_pending_backing_storage();
        if !self.has_backing_storage() {
            return None;
        }
        // A page that reads the canvas piece by piece (in tiles, or pixel by pixel) with no drawing in between finds
        // each piece still cached from the one before. Once its round trips to the Compositor have cost about as much
        // as reading the whole canvas would, it gets the whole canvas once, and every piece from then on comes from
        // that, without a round trip for each.
        let mut read_rect = rect;
        let mut round_trips = 1;
        if let Some(readback) = self.cached_readback.borrow().as_ref()
            && readback.alpha_type == alpha_type
            && readback.color_space == color_space
        {
            if readback.rect == rect {
                return Some(readback.pixels.clone());
            }
            if let Some(piece) = piece_of_readback(readback, rect) {
                return Some(piece);
            }
            round_trips = readback.round_trips.saturating_add(1);
            if let Some(whole) = self.whole_canvas_rect_for_pieces(rect, alpha_type, round_trips) {
                read_rect = whole;
            }
        }
        let pixels = {
            let backing_storage = self.backing_storage.borrow();
            let recorder = &backing_storage
                .as_ref()
                .expect("the canvas has backing storage")
                .recorder;
            recorder.flush();
            // NB: The canvas reads back the pixels that it premultiplied itself as it premultiplied them, unchanged,
            //     and unpremultiplies them here, so that it gets what keep_put_readback() keeps.
            if alpha_type == AlphaType::Unpremultiplied && self.premultiplies_pixels_itself(color_space) {
                recorder
                    .read_back_pixels(read_rect, AlphaType::Premultiplied, color_space)
                    .and_then(|premultiplied| super::pixel_frames::unpremultiplied_frame(&premultiplied, color_space))
            } else {
                recorder.read_back_pixels(read_rect, alpha_type, color_space)
            }
        };
        let pixels = pixels?;
        let readback = CachedReadback {
            pixels,
            rect: read_rect,
            alpha_type,
            color_space,
            round_trips,
        };
        let result = if read_rect == rect {
            Some(readback.pixels.clone())
        } else {
            piece_of_readback(&readback, rect)
        };
        self.cached_readback.replace(Some(readback));
        result
    }

    /// The whole canvas, when a piece of it should be read as part of the whole: unpremultiplied pixels (as
    /// getImageData() reads them) of a canvas that is not too large to hold in memory once, after enough round trips
    /// that reading it all costs no more than they did. A round trip costs about as much as reading 256 KiB.
    fn whole_canvas_rect_for_pieces(&self, rect: IntRect, alpha_type: AlphaType, round_trips: u32) -> Option<IntRect> {
        const MAXIMUM_BYTES_OF_WHOLE_CANVAS_READBACK: i64 = 16 * 1024 * 1024;
        const BYTES_READ_IN_THE_TIME_OF_A_ROUND_TRIP: i64 = 256 * 1024;
        if alpha_type != AlphaType::Unpremultiplied {
            return None;
        }
        let size = self.size.get();
        let whole = IntRect {
            x: 0,
            y: 0,
            width: size.width,
            height: size.height,
        };
        let bytes = i64::from(size.width) * i64::from(size.height) * 4;
        (whole != rect
            && size.width > 0
            && size.height > 0
            && bytes <= MAXIMUM_BYTES_OF_WHOLE_CANVAS_READBACK
            && i64::from(round_trips) * BYTES_READ_IN_THE_TIME_OF_A_ROUND_TRIP >= bytes)
            .then_some(whole)
    }

    /// Keeps `frame`, the pixels in `color_space` that putImageData() just set on the whole canvas, as the readback of
    /// the canvas, if reading them back would give exactly them: in the canvas's color space, and each opaque or
    /// transparent. putImageData() sets pixels whatever the transform, clip, global alpha and compositing are, and
    /// premultiplication keeps an opaque pixel and makes a transparent one transparent black, so the canvas reads back
    /// exactly these pixels, with transparent ones as transparent black, until it draws again. Translucent pixels come
    /// back from premultiplication with rounding that depends on where the Compositor draws the canvas, so a canvas
    /// with any of them is read back from the Compositor.
    // OPTIMIZATION: Pages that animate a canvas by reading it, changing the pixels and putting them back wait for a
    //               round trip to the Compositor on each getImageData() otherwise.
    pub(crate) fn keep_put_pixels_as_readback(&self, frame: &ImageFrameHandle, color_space: ColorSpace) {
        let size = self.size.get();
        if frame.width() != size.width
            || frame.height() != size.height
            || size.width <= 0
            || size.height <= 0
            || !frame.has_unpremultiplied_rgba8888_pixels()
            || ColorSpace::from(self.context_attributes.color_space) != color_space
        {
            return;
        }
        let (width, height) = (size.width as usize, size.height as usize);
        let row_size = width * 4;
        let pitch = frame.pitch();
        if pitch < row_size {
            return;
        }
        // SAFETY: The frame has `height` rows of `pitch` bytes, each with `width` RGBA8888 pixels, which nothing changes
        //         once it is made.
        let row = |y: usize| unsafe { core::slice::from_raw_parts(frame.pixels().as_ptr().add(y * pitch), row_size) };
        let mut has_colored_transparent_pixels = false;
        for y in 0..height {
            for pixel in row(y).chunks_exact(4) {
                match pixel[3] {
                    0xff => {}
                    0 => has_colored_transparent_pixels |= pixel[..3] != [0, 0, 0],
                    _ => return,
                }
            }
        }
        let pixels = if has_colored_transparent_pixels {
            let mut copy = Vec::with_capacity(row_size * height);
            for y in 0..height {
                copy.extend_from_slice(row(y));
            }
            for pixel in copy.chunks_exact_mut(4) {
                if pixel[3] == 0 {
                    pixel.copy_from_slice(&[0, 0, 0, 0]);
                }
            }
            // SAFETY: The copy holds `height` rows of `width` RGBA8888 pixels, `row_size` bytes apart, which the frame
            //         copies before the copy goes away.
            let copied = unsafe {
                super::canvas::image_frame_from_pixels(
                    core::ptr::NonNull::new_unchecked(copy.as_mut_ptr()),
                    row_size,
                    size.width,
                    size.height,
                    color_space,
                )
            };
            let Some(copied) = copied else {
                return;
            };
            copied
        } else {
            frame.clone()
        };
        self.cached_readback.replace(Some(CachedReadback {
            pixels,
            rect: IntRect {
                x: 0,
                y: 0,
                width: size.width,
                height: size.height,
            },
            alpha_type: AlphaType::Unpremultiplied,
            color_space,
            round_trips: 1,
        }));
    }

    /// Whether putImageData() and getImageData() premultiply and unpremultiply 8-bit pixels in `color_space` here: for a
    /// canvas with alpha in that color space.
    pub(crate) fn premultiplies_pixels_itself(&self, color_space: ColorSpace) -> bool {
        self.context_attributes.alpha && ColorSpace::from(self.context_attributes.color_space) == color_space
    }

    /// Keeps `pixels`, the unpremultiplied pixels of the rectangle that putImageData() just set and premultiplied
    /// itself, as the readback of the canvas: reading them back gives exactly them until the canvas draws again.
    pub(crate) fn keep_put_readback(&self, pixels: ImageFrameHandle, rect: IntRect, color_space: ColorSpace) {
        self.cached_readback.replace(Some(CachedReadback {
            pixels,
            rect,
            alpha_type: AlphaType::Unpremultiplied,
            color_space,
            round_trips: 1,
        }));
    }

    pub(crate) fn drop_cached_readback(&self) {
        self.cached_readback.replace(None);
    }

    pub(crate) fn set_size(&self, size: IntSize) {
        if self.size.get() == size {
            return;
        }
        self.size.set(size);
        self.discard_backing_storage();
    }

    pub(crate) fn prepare_for_compositing(&self) {
        self.connect_pending_backing_storage();
        if let Some(backing_storage) = self.backing_storage.borrow().as_ref() {
            backing_storage.recorder.present();
        }
    }

    pub(crate) fn canvas_id(&self) -> Option<CanvasId> {
        self.backing_storage
            .borrow()
            .as_ref()
            .and_then(|backing_storage| backing_storage.recorder.canvas_id())
    }

    fn full_rect(&self) -> FloatRect {
        let size = self.size.get();
        #[allow(
            clippy::cast_precision_loss,
            reason = "the rectangle is in floats, as the C++ had it"
        )]
        FloatRect::new(0.0, 0.0, size.width as f32, size.height as f32)
    }

    /// https://html.spec.whatwg.org/multipage/canvas.html#reset-the-rendering-context-to-its-default-state
    pub(crate) fn reset_to_default_state(&self) {
        let has_recorder = self.has_backing_storage() && self.recorder_is_ready();

        // 1. Clear canvas's bitmap to transparent black.
        // NB: The clear is recorded after the reset of the recorder, which happens in step 4. The recorded clear is
        //     then not under the transformation matrix and the clipping region of the drawing state that is reset,
        //     so it clears the whole bitmap.
        if has_recorder {
            let rect = self.full_rect();
            let color = self.clear_color();
            self.record(|recorder| {
                recorder.reset();
                recorder.clear_rect(rect, color);
            });
        }

        // 2. Empty the list of subpaths in the context's current default path.
        self.clear_path();

        // 3. Clear the context's drawing state stack.
        // 4. Reset everything that drawing state consists of to their initial values.
        self.states.replace(vec![DrawingState::default()]);
        self.path_transform.set(AffineTransform::identity());

        if has_recorder {
            self.did_draw();
        }
        // NB: An alpha canvas is cleared to transparent black, and one without alpha to opaque black.
        self.known_blank.set(self.context_attributes.alpha);
    }

    /// Clears the bitmap of an OffscreenCanvas when transferToImageBitmap() takes it.
    pub(crate) fn replace_bitmap_with_cleared_bitmap(&self) {
        self.cached_readback.replace(None);
        // NB: The new bitmap is origin-clean, but the fill and stroke styles only taint the context when they are set.
        //     A pattern that is not origin-clean and is still a style of the context, or of a state on the stack,
        //     could then draw onto a clean bitmap, so the flag stays unset while one is.
        let holds_a_tainted_style = self
            .states
            .borrow()
            .iter()
            .any(|state| state.fill_style.is_not_origin_clean() || state.stroke_style.is_not_origin_clean());
        self.origin_clean.set(!holds_a_tainted_style);
        if !self.has_backing_storage() {
            return;
        }
        let color = self.clear_color();
        if self.record_if_ready(|recorder| recorder.clear_canvas(color)) {
            self.did_draw();
        }
    }

    /// Sets the transformation matrix of the recorder to the current one.
    pub(crate) fn flush_transform(&self) {
        let transform = self.drawing_state().transform;
        self.record_if_ready(|recorder| recorder.set_transform(transform));
    }

    /// What the font of the current drawing state is resolved with, for the CSS values that are resolved against the
    /// canvas.
    pub(crate) fn font_metrics_source(&self) -> FontMetricsSource {
        FontMetricsSource::of(self.drawing_state().font.as_ref())
    }

    /// https://drafts.csswg.org/css-color-4/#parse-a-css-color-value
    /// NB: The color is resolved in sRGB and in the color space of the context.
    pub(crate) fn parse_a_css_color_value(&self, value: &Utf16String) -> Option<CanvasColor> {
        // To parse a CSS <color> value, given a string input, and an optional context element element:

        // 1. Parse input as a <color>. If the result is failure, return failure; otherwise, let color be the result.
        let input_is_cacheable = value.length_in_code_units() <= MAX_COLOR_CACHE_INPUT_LENGTH;
        let mut cached = None;
        if input_is_cacheable {
            let mut color_cache = self.color_cache.borrow_mut();
            if let Some(index) = color_cache.iter().position(|entry| entry.input == *value) {
                let entry = color_cache.remove(index);
                cached = Some((entry.parsed_value.clone(), entry.resolved_color));
                color_cache.push(entry);
            }
        }

        let (color, resolved_color) = match cached {
            Some(cached) => cached,
            None => {
                let resolved_color = match value.as_units() {
                    ak::Utf16StringUnits::Ascii(units) => libweb_rust::parse_simple_color_ascii(units),
                    ak::Utf16StringUnits::Latin1(units) => libweb_rust::parse_simple_color_utf16(
                        &units.iter().map(|&unit| u16::from(unit)).collect::<Vec<_>>(),
                    ),
                    ak::Utf16StringUnits::Utf16(units) => libweb_rust::parse_simple_color_utf16(units),
                }
                .map(|srgb| {
                    let color_space = self.context_attributes.color_space as u8;
                    let [red, green, blue, alpha] =
                        libweb_rust::srgb_color_in_predefined_color_space(srgb, color_space);
                    let [srgb_red, srgb_green, srgb_blue, srgb_alpha] = srgb;
                    CanvasColor {
                        srgb: Color::from_rgba(srgb_red, srgb_green, srgb_blue, srgb_alpha),
                        in_color_space: Color::from_rgba(red, green, blue, alpha),
                    }
                });
                let color = if resolved_color.is_none() {
                    parse_color(value)
                } else {
                    None
                };
                if input_is_cacheable {
                    let mut color_cache = self.color_cache.borrow_mut();
                    if color_cache.len() == MAX_COLOR_CACHE_SIZE {
                        color_cache.remove(0);
                    }
                    color_cache.push(ColorCacheEntry {
                        input: value.clone(),
                        parsed_value: color.clone(),
                        resolved_color,
                    });
                }
                (color, resolved_color)
            }
        };

        if resolved_color.is_some() {
            return resolved_color;
        }
        let color = color?;

        // 2. Let used color be the result of resolving color to a used color. If the value of other properties on the
        //    element a <color> is on is required to do the resolution (such as resolving a currentcolor or system
        //    color), use element if it was passed, or the initial values of the properties if not.
        // AD-HOC: The spec tells us to use the element's properties as context but doesn't tell us how to resolve other
        //         context dependent values (e.g. viewport relative lengths). This also differs from how font-relative
        //         lengths are absolutized (i.e. using the canvas' font rather than the element's) in other canvas values
        //         (e.g. letterSpacing) so we instead use a computation context based on the drawing state. See
        //         https://github.com/whatwg/html/issues/12505.
        let used_color =
            self.canvas
                .resolve_color(&color, self.font_metrics_source(), self.context_attributes.color_space);

        // 3. Return used color.
        Some(used_color)
    }

    /// Sets the font of the current drawing state, unless the value is not a CSS font.
    pub(crate) fn assign_font(&self, vm: &Vm, font: &Utf16String) {
        let font_selection = FontSelection::of(&self.drawing_state());
        if let Some(font) = self.canvas.resolve_font(font, font_selection) {
            self.drawing_state_mut(vm).font = Some(font);
        }
    }

    /// Whether the direction of text is 'rtl', as step 7 of the text preparation algorithm determines it,
    /// https://html.spec.whatwg.org/multipage/canvas.html#text-preparation-algorithm
    pub(crate) fn direction_is_rtl(&self) -> bool {
        match self.drawing_state().direction {
            // If the target object's direction attribute has the value "ltr": Let direction be 'ltr'.
            CanvasDirection::Ltr => false,
            // If the target object's direction attribute has the value "rtl": Let direction be 'rtl'.
            CanvasDirection::Rtl => true,
            // If the target object's direction attribute has the value "inherit":
            // 1. Let sourceObject be object's font style source object.
            // 2. If sourceObject is a canvas element, then let direction be sourceObject's directionality.
            // 3. Otherwise:
            //    1. Assert: sourceObject is an OffscreenCanvas object.
            //    2. Let direction be sourceObject's inherited direction.
            CanvasDirection::Inherit => self.canvas.directionality_is_rtl(),
        }
    }

    /// Resolves the font of the current drawing state again, after a change to the text drawing styles that select
    /// its fonts.
    pub(crate) fn font_selection_did_change(&self, vm: &Vm) {
        let font = self.drawing_state().font.as_ref().map(|font| font.serialized.clone());
        if let Some(font) = font {
            self.assign_font(vm, &font);
        }
    }

    /// The word spacing of the current drawing state in CSS pixels.
    pub(crate) fn resolved_word_spacing(&self) -> f32 {
        let word_spacing = self.drawing_state().word_spacing.clone();
        match word_spacing {
            Some(word_spacing) => self
                .canvas
                .resolve_length(&word_spacing.length, self.font_metrics_source()),
            None => 0.0,
        }
    }

    /// The font of the current drawing state, which is resolved the first time the context needs one, and again when
    /// the fonts that the canvas can use change.
    pub(crate) fn current_font(&self, vm: &Vm) -> ResolvedFont {
        // When font style value is empty load default font
        if self.drawing_state().font.is_none() {
            self.assign_font(vm, &Utf16String::from_ascii(b"10px sans-serif"));
        }

        // NB: Drawing states, including saved states, retain their cascades across font loads and font-display
        //     transitions. Refresh them lazily so cached invisible fallback glyphs and metrics cannot outlive the font
        //     environment that selected them.
        let font = self
            .drawing_state()
            .font
            .clone()
            .expect("a context has a font once it is set");
        if font.environment_generation != self.canvas.font_environment_generation() {
            self.assign_font(vm, &font.serialized);
            return self
                .drawing_state()
                .font
                .clone()
                .expect("a context has a font once it is set");
        }
        font
    }

    /// The letter spacing of the current drawing state in CSS pixels.
    pub(crate) fn resolved_letter_spacing(&self) -> f32 {
        let letter_spacing = self.drawing_state().letter_spacing.clone();
        match letter_spacing {
            Some(letter_spacing) => self
                .canvas
                .resolve_length(&letter_spacing.length, self.font_metrics_source()),
            None => 0.0,
        }
    }

    /// How a draw composites under the current drawing state.
    pub(crate) fn compositing(state: &DrawingState) -> Compositing<'_> {
        Compositing {
            filter: state.filter.as_deref(),
            global_alpha: state.global_alpha,
            compositing_and_blending_operator: state.current_compositing_and_blending_operator,
            shadow: Self::shadow_of(state),
        }
    }

    /// The shadow of a draw, unless the draw casts none, https://html.spec.whatwg.org/multipage/canvas.html#shadows
    fn shadow_of(state: &DrawingState) -> Option<Canvas2DShadow> {
        // NB: A draw with the copy operator replaces the whole bitmap with its source, which would replace its shadow.
        if state.current_compositing_and_blending_operator == CompositingAndBlendingOperator::Copy {
            return None;
        }

        // Shadows are only drawn if the opacity component of the alpha component of the shadow color is nonzero and
        // either the shadowBlur is nonzero, or the shadowOffsetX is nonzero, or the shadowOffsetY is nonzero.
        if state.shadow_color.alpha() == 0 {
            return None;
        }
        if state.shadow_blur == 0.0 && state.shadow_offset_x == 0.0 && state.shadow_offset_y == 0.0 {
            return None;
        }
        Some(Canvas2DShadow {
            color: state.shadow_color.in_color_space,
            offset_x: state.shadow_offset_x,
            offset_y: state.shadow_offset_y,
            blur: state.shadow_blur,
        })
    }

    /// https://html.spec.whatwg.org/multipage/canvas.html#drawing-model
    /// 7. Composite B within the clipping region over the current output bitmap using the current compositing and
    ///    blending operator.
    /// NB: A transparent source paint changes nothing only under source-over.
    fn transparent_source_paint_can_be_ignored(state: &DrawingState) -> bool {
        state.current_compositing_and_blending_operator == CompositingAndBlendingOperator::SourceOver
    }

    pub(crate) fn fill_internal(&self, path: &Path, winding_rule: WindingRule) {
        if !self.recorder_is_ready() {
            return;
        }
        {
            let state = self.drawing_state();
            if !state.fill_style.is_visible() && Self::transparent_source_paint_can_be_ignored(&state) {
                return;
            }
        }

        let path_bytes = path.serialize_to_bytes();
        {
            let state = self.drawing_state();
            self.record(|recorder| {
                let paint = paint_of(recorder, &state.fill_style, self.context_attributes.color_space);
                recorder.fill_path(&path_bytes, &paint, winding_rule, &Self::compositing(&state));
            });
        }
        self.did_draw();
    }

    pub(crate) fn stroke_internal(&self, path: &Path) {
        if !self.recorder_is_ready() {
            return;
        }
        {
            let state = self.drawing_state();
            if !state.stroke_style.is_visible() && Self::transparent_source_paint_can_be_ignored(&state) {
                return;
            }
        }

        let dash_array = self.drawing_state().dash_array();
        let path_bytes = path.serialize_to_bytes();

        {
            let state = self.drawing_state();
            let stroke = Stroke {
                thickness: state.line_width,
                cap_style: state.cap_style(),
                join_style: state.join_style(),
                miter_limit: state.miter_limit,
                dash_array: &dash_array,
                dash_offset: state.line_dash_offset,
            };
            self.record(|recorder| {
                let paint = paint_of(recorder, &state.stroke_style, self.context_attributes.color_space);
                recorder.stroke_path(&path_bytes, &paint, &stroke, &Self::compositing(&state));
            });
        }
        self.did_draw();
    }

    pub(crate) fn clip_internal(&self, vm: &Vm, path: &Path, winding_rule: WindingRule) {
        if !self.recorder_is_ready() {
            return;
        }
        self.drawing_state_mut(vm).clipped = true;
        let path_bytes = path.serialize_to_bytes();
        self.record(|recorder| recorder.clip_path(&path_bytes, winding_rule));
    }
}

/// The transform translated by (x, y) in its own coordinates, as Gfx::AffineTransform::translate().
pub(crate) fn translated(transform: AffineTransform, x: f32, y: f32) -> AffineTransform {
    let [a, b, c, d, e, f] = transform.values;
    if a == 1.0 && b == 0.0 && c == 0.0 && d == 1.0 {
        return AffineTransform::new(a, b, c, d, e + x, f + y);
    }
    AffineTransform::new(a, b, c, d, e + (x * a + y * c), f + (x * b + y * d))
}

/// The transform scaled by (x, y) in its own coordinates, as Gfx::AffineTransform::scale().
pub(crate) fn scaled(transform: AffineTransform, x: f32, y: f32) -> AffineTransform {
    let [a, b, c, d, e, f] = transform.values;
    AffineTransform::new(a * x, b * x, c * y, d * y, e, f)
}

/// The transform multiplied by another, which applies first, as Gfx::AffineTransform::multiply().
pub(crate) fn multiply_transforms(transform: AffineTransform, other: AffineTransform) -> AffineTransform {
    if other.is_identity() {
        return transform;
    }
    let [a, b, c, d, e, f] = transform.values;
    let [oa, ob, oc, od, oe, of] = other.values;
    AffineTransform::new(
        oa * a + ob * c,
        oa * b + ob * d,
        oc * a + od * c,
        oc * b + od * d,
        oe * a + of * c + e,
        oe * b + of * d + f,
    )
}

/// The transform rotated by the angle in radians, as Gfx::AffineTransform::rotate_radians().
pub(crate) fn rotated(transform: AffineTransform, radians: f32) -> AffineTransform {
    let (sin, cos) = math::sincos(radians);
    multiply_transforms(transform, AffineTransform::new(cos, sin, -sin, cos, 0.0, 0.0))
}
