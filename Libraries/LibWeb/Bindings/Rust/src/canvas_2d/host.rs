/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! The transport of a 2D canvas in the product: the stream of its Web::Compositor::CompositorHost, and the
//! CompositorConnection of LibWeb, through the C ABI that Libraries/LibWeb/Compositor/Canvas2DStreamFFI.cpp gives it.

use core::cell::{Cell, RefCell};
use core::ffi::c_void;
use core::ptr::NonNull;
use std::ops::Range;
use std::rc::Rc;
use std::time::{Duration, Instant};

use libcompositing_rust::display_list::canvas_2d_recorder::{
    AlphaType, ColorSpace, MAX_PENDING_COMMANDS, Transport, is_valid_canvas_2d_size,
};
use libcompositing_rust::display_list::commands::{CanvasId, FontResourceId, ImageFrameResourceId};
use libcompositing_rust::ipc_types::compositor_web_content_server::messages::{
    CreateCanvas2dContext, DestroyCanvas2dContext, ReadBackCanvas2dPixels, ReserveCanvasIds,
};
use libgfx_rust::font::FontHandle;
use libgfx_rust::image_frame::ImageFrameHandle;
use libgfx_rust::{IntRect, IntSize};

use crate::compositor_connection::{CompositorConnection, SharedBuffer};

use super::stream::{Canvas2DStream, flush, shared_stream};

unsafe extern "C" {
    fn web_canvas_2d_connection_post_stream_batch_fonts_and_image_frames(
        connection: *mut c_void,
        fonts: *const *const c_void,
        font_count: usize,
        image_frames: *const *const c_void,
        image_frame_count: usize,
    ) -> bool;
    fn web_canvas_2d_video_frame_hold_ref(hold: *mut c_void);
    fn web_canvas_2d_video_frame_hold_unref(hold: *mut c_void);
    fn web_canvas_2d_video_frame_hold_note_sent_to_compositor(hold: *mut c_void);
}

struct ReservedCanvasIds {
    connection_serial: u64,
    ids: Range<u64>,
}

thread_local! {
    static RESERVED_CANVAS_IDS: RefCell<Option<ReservedCanvasIds>> = const { RefCell::new(None) };
}

// SAFETY (of every call below): The connection is live, and the fonts and image frames are lent for the call, in which
// C++ takes references of its own.
impl CompositorConnection {
    fn reserve_context_id(self, size: IntSize) -> Option<CanvasId> {
        // NB: The Compositor refuses the same sizes, so a context it is asked to create always exists afterwards.
        if !is_valid_canvas_2d_size(size) {
            return None;
        }
        let connection_serial = self.serial();
        let reserved_id = RESERVED_CANVAS_IDS.with_borrow_mut(|reserved| {
            reserved
                .as_mut()
                .filter(|reserved| reserved.connection_serial == connection_serial)
                .and_then(|reserved| reserved.ids.next())
        });
        if let Some(canvas_id) = reserved_id {
            return Some(CanvasId(canvas_id));
        }
        // OPTIMIZATION: Creating a context is asynchronous, under an ID from a range reserved up front. A synchronous
        //               reply would wait for the Compositor to replay every canvas command queued before it.
        let response = self.send_sync(ReserveCanvasIds)?;
        let first_canvas_id = response.first_canvas_id.0;
        let mut ids = first_canvas_id..first_canvas_id.checked_add(response.count)?;
        let canvas_id = ids.next();
        RESERVED_CANVAS_IDS.set(Some(ReservedCanvasIds { connection_serial, ids }));
        canvas_id.map(CanvasId)
    }

    pub(crate) fn post_stream_batch_fonts_and_image_frames(
        self,
        fonts: &[&FontHandle],
        image_frames: &[&ImageFrameHandle],
    ) -> bool {
        let fonts: Vec<*const c_void> = fonts.iter().map(|font| font.as_raw()).collect();
        let image_frames: Vec<*const c_void> = image_frames.iter().map(|frame| frame.as_raw()).collect();
        unsafe {
            web_canvas_2d_connection_post_stream_batch_fonts_and_image_frames(
                self.as_ptr(),
                fonts.as_ptr(),
                fonts.len(),
                image_frames.as_ptr(),
                image_frames.len(),
            )
        }
    }

    fn read_back_pixels(
        self,
        canvas_id: CanvasId,
        rect: IntRect,
        alpha_type: AlphaType,
        color_space: ColorSpace,
    ) -> Option<ImageFrameHandle> {
        let size = usize::try_from(rect.width)
            .ok()?
            .checked_mul(usize::try_from(rect.height).ok()?)?
            .checked_mul(4)?;
        let pixels = SharedBuffer::create(size)?;
        let response = self.send_sync(ReadBackCanvas2dPixels {
            canvas_id,
            rect,
            alpha_type,
            color_space: color_space.into(),
            pixels: pixels.for_message(),
        })?;
        let IntSize { width, height } = response.size;
        if width <= 0 || height <= 0 {
            return None;
        }
        pixels.into_image_frame(width, height, alpha_type, color_space)
    }
}

pub(crate) struct VideoFrameHold(NonNull<c_void>);

// SAFETY (of every call below): The value owns a reference to the hold.
impl VideoFrameHold {
    /// # Safety
    ///
    /// `hold` must be a VideoFrameHold, one reference to which the value takes over.
    pub(crate) unsafe fn adopt(hold: NonNull<c_void>) -> Self {
        Self(hold)
    }

    pub(crate) fn is_same_hold_as(&self, other: &Self) -> bool {
        self.0 == other.0
    }

    pub(crate) fn note_sent_to_compositor(&self) {
        unsafe { web_canvas_2d_video_frame_hold_note_sent_to_compositor(self.0.as_ptr()) };
    }
}

impl Clone for VideoFrameHold {
    fn clone(&self) -> Self {
        unsafe { web_canvas_2d_video_frame_hold_ref(self.0.as_ptr()) };
        Self(self.0)
    }
}

impl Drop for VideoFrameHold {
    fn drop(&mut self) {
        unsafe { web_canvas_2d_video_frame_hold_unref(self.0.as_ptr()) };
    }
}

#[repr(C)]
pub(crate) struct TransportAbi {
    pub(crate) stream: *mut c_void,
    pub(crate) connection: *mut c_void,
}

impl Default for TransportAbi {
    fn default() -> Self {
        Self {
            stream: core::ptr::null_mut(),
            connection: core::ptr::null_mut(),
        }
    }
}

/// The most that the journal of one canvas keeps, in bytes of records and of the pixels of the image frames they name.
const MAX_JOURNAL_BYTES: usize = 16 * 1024 * 1024;
/// The most that the journals of every canvas of a thread keep together.
const MAX_JOURNAL_BYTES_OF_THREAD: usize = 64 * 1024 * 1024;

thread_local! {
    static JOURNAL_BYTES_OF_THREAD: Cell<usize> = const { Cell::new(0) };
    static PENDING_TRANSPORT_COUNT: Cell<usize> = const { Cell::new(0) };
}

/// The number of canvases of this thread that wait for a Compositor, with what they drew in their journals.
pub(crate) fn pending_transport_count() -> usize {
    PENDING_TRANSPORT_COUNT.get()
}

/// One step of what a canvas drew while it had no Compositor: a record with the resources it names, or a present.
enum JournalEntry {
    Command {
        record: Vec<u8>,
        fonts: Vec<FontHandle>,
        image_frames: Vec<ImageFrameHandle>,
        video_frame_holds: Vec<VideoFrameHold>,
    },
    Present,
}

/// What a canvas draws before its page is connected to a Compositor, such as in the first seconds after the browser
/// starts, while it decides how the Compositor paints. Once a Compositor is reachable, the canvas gets its context
/// there and the journal is replayed into it, so nothing that was drawn in the meantime is lost.
#[derive(Default)]
pub(crate) struct Journal {
    parameters: Option<(IntSize, bool, bool, ColorSpace)>,
    entries: Vec<JournalEntry>,
    // Resources added for the record that comes next.
    fonts: Vec<FontHandle>,
    image_frames: Vec<ImageFrameHandle>,
    bytes: usize,
    // A journal that grew too large keeps nothing more, and the canvas starts empty in the Compositor, as it did before
    // there were journals.
    overflowed: bool,
}

impl Journal {
    fn charge(&mut self, bytes: usize) -> bool {
        if self.overflowed {
            return false;
        }
        let thread_bytes = JOURNAL_BYTES_OF_THREAD.get();
        if self.bytes.saturating_add(bytes) > MAX_JOURNAL_BYTES
            || thread_bytes.saturating_add(bytes) > MAX_JOURNAL_BYTES_OF_THREAD
        {
            self.clear();
            self.overflowed = true;
            return false;
        }
        self.bytes += bytes;
        JOURNAL_BYTES_OF_THREAD.set(thread_bytes + bytes);
        true
    }

    fn clear(&mut self) {
        JOURNAL_BYTES_OF_THREAD.set(JOURNAL_BYTES_OF_THREAD.get().saturating_sub(self.bytes));
        self.bytes = 0;
        self.entries.clear();
        self.fonts.clear();
        self.image_frames.clear();
    }

    fn add_font(&mut self, font: &FontHandle) {
        if self.charge(64) {
            self.fonts.push(font.clone());
        }
    }

    fn add_image_frame(&mut self, frame: &ImageFrameHandle) {
        if self.charge(frame.size_in_bytes()) {
            self.image_frames.push(frame.clone());
        }
    }

    fn append_command(&mut self, record: &[u8]) {
        if !self.charge(record.len()) {
            return;
        }
        self.entries.push(JournalEntry::Command {
            record: record.to_vec(),
            fonts: std::mem::take(&mut self.fonts),
            image_frames: std::mem::take(&mut self.image_frames),
            video_frame_holds: Vec::new(),
        });
    }

    fn retain_video_frame_hold(&mut self, hold: &VideoFrameHold) {
        if self.overflowed {
            return;
        }
        if let Some(JournalEntry::Command { video_frame_holds, .. }) = self.entries.last_mut()
            && !video_frame_holds.last().is_some_and(|last| last.is_same_hold_as(hold))
        {
            video_frame_holds.push(hold.clone());
        }
    }

    fn record_present(&mut self) {
        if !self.overflowed && !matches!(self.entries.last(), Some(JournalEntry::Present)) {
            self.entries.push(JournalEntry::Present);
        }
    }

    /// The size and attributes the canvas asked its context for.
    pub(crate) fn parameters(&self) -> Option<(IntSize, bool, bool, ColorSpace)> {
        self.parameters
    }

    /// Replays what the canvas drew into the context of `transport`, which has just been created, in batches the size
    /// that recording makes them.
    pub(crate) fn replay_into(&self, transport: &CompositorTransport) {
        for entry in &self.entries {
            match entry {
                JournalEntry::Command {
                    record,
                    fonts,
                    image_frames,
                    video_frame_holds,
                } => {
                    if transport.pending_command_count() >= MAX_PENDING_COMMANDS {
                        transport.flush();
                    }
                    for font in fonts {
                        transport.add_font(font);
                    }
                    for frame in image_frames {
                        transport.add_image_frame(frame);
                    }
                    transport.append_command(record);
                    for hold in video_frame_holds {
                        transport.retain_video_frame_hold(hold);
                    }
                }
                JournalEntry::Present => transport.record_present(),
            }
        }
    }
}

impl Drop for Journal {
    fn drop(&mut self) {
        self.clear();
    }
}

/// How long a canvas that drew into a journal before its page had a Compositor keeps recording into it once the journal
/// was replayed there. At start-up, the browser may replace its first Compositor within moments, such as when GPU
/// presentation turns out not to work; the canvas then goes back to its journal instead of losing what it drew.
const KEEP_JOURNAL_AFTER_CONNECTING: Duration = Duration::from_secs(15);

struct KeptJournal {
    journal: Journal,
    until: Instant,
}

impl KeptJournal {
    fn record(cell: &RefCell<Option<KeptJournal>>, record: impl FnOnce(&mut Journal)) {
        let mut kept = cell.borrow_mut();
        let Some(kept_journal) = kept.as_mut() else {
            return;
        };
        if kept_journal.journal.overflowed || Instant::now() >= kept_journal.until {
            *kept = None;
            return;
        }
        record(&mut kept_journal.journal);
    }
}

enum Link {
    Compositor {
        stream: Rc<RefCell<Canvas2DStream>>,
        connection: CompositorConnection,
        connection_serial: u64,
        // What the canvas drew, from its journal on, while it is new in a Compositor that the browser may still
        // replace (see KEEP_JOURNAL_AFTER_CONNECTING).
        kept_journal: RefCell<Option<KeptJournal>>,
    },
    // The page has no Compositor yet; what the canvas draws waits in the journal.
    Pending(RefCell<Journal>),
}

pub(crate) struct CompositorTransport {
    link: Link,
    canvas_id: Cell<Option<CanvasId>>,
}

impl CompositorTransport {
    /// # Safety
    ///
    /// The transport must be one that LibWeb has just handed over. Without a connection, it is one for a canvas whose
    /// page has no Compositor yet.
    pub(crate) unsafe fn adopt(transport: TransportAbi) -> Self {
        let Some(connection) = NonNull::new(transport.connection) else {
            PENDING_TRANSPORT_COUNT.set(PENDING_TRANSPORT_COUNT.get() + 1);
            return Self {
                link: Link::Pending(RefCell::new(Journal::default())),
                canvas_id: Cell::new(None),
            };
        };
        let stream = NonNull::new(transport.stream).expect("LibWeb passes the stream of the host");
        // SAFETY: The value owns a reference to the connection, which it gives up when dropped.
        let connection = unsafe { CompositorConnection::lent(connection) };
        Self {
            link: Link::Compositor {
                // SAFETY: The host keeps the stream while it hands it out.
                stream: unsafe { shared_stream(stream) },
                connection,
                connection_serial: connection.serial(),
                kept_journal: RefCell::new(None),
            },
            canvas_id: Cell::new(None),
        }
    }

    /// A transport that waits for a Compositor again, with the journal of what the canvas drew.
    pub(crate) fn pending_with_journal(journal: Journal) -> Self {
        PENDING_TRANSPORT_COUNT.set(PENDING_TRANSPORT_COUNT.get() + 1);
        Self {
            link: Link::Pending(RefCell::new(journal)),
            canvas_id: Cell::new(None),
        }
    }

    /// Keeps recording into `journal`, just replayed into this transport, for a while (see KEEP_JOURNAL_AFTER_CONNECTING).
    pub(crate) fn keep_journal(&self, journal: Journal) {
        if let Link::Compositor { kept_journal, .. } = &self.link
            && !journal.overflowed
        {
            kept_journal.replace(Some(KeptJournal {
                journal,
                until: Instant::now() + KEEP_JOURNAL_AFTER_CONNECTING,
            }));
        }
    }

    /// The journal this transport still keeps, which it gives up.
    pub(crate) fn take_kept_journal(&self) -> Option<Journal> {
        let Link::Compositor { kept_journal, .. } = &self.link else {
            return None;
        };
        let kept = kept_journal.take()?;
        (!kept.journal.overflowed && Instant::now() < kept.until).then_some(kept.journal)
    }

    /// Whether the canvas waits for a Compositor, with what it draws in its journal.
    pub(crate) fn is_pending(&self) -> bool {
        matches!(self.link, Link::Pending(_))
    }

    /// The journal of a pending transport, which leaves it empty.
    pub(crate) fn take_journal(&self) -> Option<Journal> {
        match &self.link {
            Link::Pending(journal) => Some(std::mem::take(&mut *journal.borrow_mut())),
            Link::Compositor { .. } => None,
        }
    }

    fn recording_canvas_id(&self) -> CanvasId {
        self.canvas_id
            .get()
            .expect("a canvas records once its context is created")
    }
}

impl Drop for CompositorTransport {
    fn drop(&mut self) {
        match &self.link {
            // SAFETY: The value owns a reference to the connection.
            Link::Compositor { connection, .. } => unsafe { connection.release() },
            Link::Pending(_) => PENDING_TRANSPORT_COUNT.set(PENDING_TRANSPORT_COUNT.get().saturating_sub(1)),
        }
    }
}

impl Transport for CompositorTransport {
    type Font = FontHandle;
    type ImageFrame = ImageFrameHandle;
    type VideoFrameHold = VideoFrameHold;

    fn create_context(&self, size: IntSize, alpha: bool, will_read_frequently: bool, color_space: ColorSpace) -> bool {
        let connection = match &self.link {
            Link::Compositor { connection, .. } => *connection,
            Link::Pending(journal) => {
                // NB: The Compositor refuses the same sizes, so a journal is only kept for a context it will create.
                if !is_valid_canvas_2d_size(size) {
                    return false;
                }
                journal.borrow_mut().parameters = Some((size, alpha, will_read_frequently, color_space));
                return true;
            }
        };
        assert!(self.canvas_id.get().is_none(), "a transport creates one context");
        let Some(canvas_id) = connection.reserve_context_id(size) else {
            return false;
        };
        let Some(poster) = connection.poster_while_compositor_is_reachable() else {
            return false;
        };
        let message = CreateCanvas2dContext {
            canvas_id,
            size,
            alpha,
            will_read_frequently,
            color_space: color_space.into(),
        };
        if !connection.post_or_lose_compositor(&poster, message) {
            return false;
        }
        self.canvas_id.set(Some(canvas_id));
        true
    }

    fn canvas_id(&self) -> Option<CanvasId> {
        self.canvas_id.get()
    }

    fn destroy_context(&self) {
        let Link::Compositor { connection, .. } = &self.link else {
            return;
        };
        let Some(canvas_id) = self.canvas_id.take() else {
            return;
        };
        if let Some(poster) = connection.poster_while_compositor_is_reachable() {
            connection.post_or_lose_compositor(&poster, DestroyCanvas2dContext { canvas_id });
        }
    }

    fn append_command(&self, record: &[u8]) {
        match &self.link {
            Link::Compositor {
                stream,
                connection_serial,
                kept_journal,
                ..
            } => {
                let canvas_id = self.recording_canvas_id();
                stream
                    .borrow_mut()
                    .append_command(*connection_serial, canvas_id, record);
                KeptJournal::record(kept_journal, |journal| journal.append_command(record));
            }
            Link::Pending(journal) => journal.borrow_mut().append_command(record),
        }
    }

    fn add_font(&self, font: &FontHandle) -> FontResourceId {
        match &self.link {
            Link::Compositor { stream, kept_journal, .. } => {
                KeptJournal::record(kept_journal, |journal| journal.add_font(font));
                stream.borrow_mut().add_font(font)
            }
            Link::Pending(journal) => {
                journal.borrow_mut().add_font(font);
                FontResourceId(font.id().0)
            }
        }
    }

    fn add_image_frame(&self, frame: &ImageFrameHandle) -> ImageFrameResourceId {
        match &self.link {
            Link::Compositor { stream, kept_journal, .. } => {
                KeptJournal::record(kept_journal, |journal| journal.add_image_frame(frame));
                stream.borrow_mut().add_image_frame(frame)
            }
            Link::Pending(journal) => {
                journal.borrow_mut().add_image_frame(frame);
                ImageFrameResourceId(frame.id())
            }
        }
    }

    fn retain_video_frame_hold(&self, hold: &VideoFrameHold) {
        match &self.link {
            Link::Compositor { stream, kept_journal, .. } => {
                KeptJournal::record(kept_journal, |journal| journal.retain_video_frame_hold(hold));
                stream.borrow_mut().retain_video_frame_hold(hold);
            }
            Link::Pending(journal) => journal.borrow_mut().retain_video_frame_hold(hold),
        }
    }

    fn record_present(&self) {
        match &self.link {
            Link::Compositor {
                stream,
                connection_serial,
                kept_journal,
                ..
            } => {
                let canvas_id = self.recording_canvas_id();
                stream.borrow_mut().record_present(*connection_serial, canvas_id);
                KeptJournal::record(kept_journal, Journal::record_present);
            }
            Link::Pending(journal) => journal.borrow_mut().record_present(),
        }
    }

    fn pending_command_count(&self) -> usize {
        match &self.link {
            Link::Compositor { stream, .. } => stream.borrow().pending_command_count(),
            // NB: A journal is never flushed; it is replayed once there is a Compositor.
            Link::Pending(_) => 0,
        }
    }

    fn pending_byte_count(&self) -> usize {
        match &self.link {
            Link::Compositor { stream, .. } => stream.borrow().pending_byte_count(),
            Link::Pending(_) => 0,
        }
    }

    fn flush(&self) {
        if let Link::Compositor { stream, connection, .. } = &self.link {
            flush(stream, *connection);
        }
    }

    fn read_back_pixels(
        &self,
        rect: IntRect,
        alpha_type: AlphaType,
        color_space: ColorSpace,
    ) -> Option<ImageFrameHandle> {
        let Link::Compositor { connection, .. } = &self.link else {
            return None;
        };
        let canvas_id = self.canvas_id.get()?;
        connection.read_back_pixels(canvas_id, rect, alpha_type, color_space)
    }
}
