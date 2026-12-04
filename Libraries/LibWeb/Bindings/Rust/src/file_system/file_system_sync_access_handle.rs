/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! FileSystemSyncAccessHandle, https://fs.spec.whatwg.org/#api-filesystemsyncaccesshandle
//!
//! The browser process holds the file open for the handle; each method is one request to it, which a worker thread
//! may wait for.

use core::cell::Cell;

use libjs_rust::api::{Gc, Realm, Trace};

use super::client::{Operation, Request, Status};
use super::file_system_file_handle::FileSystemSyncAccessHandleMode;
use crate::bindings::conversions::BufferSource;
use crate::bindings::environment_settings_object::relevant_settings_object;
use crate::bindings::interface::Wrappable;
use crate::bindings::{CallContext, Exception, WebIdlResult};
use crate::webidl::buffers::AllowSharedBufferSource;

/// The dictionary FileSystemReadWriteOptions of FileSystem/FileSystemSyncAccessHandle.idl.
pub(crate) struct FileSystemReadWriteOptions {
    pub(crate) at: Option<u64>,
}

// https://fs.spec.whatwg.org/#filesystemsyncaccesshandle
#[derive(Trace)]
#[gc(crate = libjs_rust)]
pub(crate) struct FileSystemSyncAccessHandle {
    realm: Gc<Realm>,
    // The handle in the browser process, until [[state]] is "closed".
    #[gc(untraced)]
    id: Cell<Option<u64>>,
    // https://fs.spec.whatwg.org/#filesystemsyncaccesshandle-file-position-cursor
    #[gc(untraced)]
    file_position_cursor: Cell<u64>,
    #[gc(untraced)]
    mode: FileSystemSyncAccessHandleMode,
}

impl Wrappable for FileSystemSyncAccessHandle {
    fn relevant_realm(&self) -> Option<Gc<Realm>> {
        Some(self.realm)
    }
}

fn closed() -> Exception {
    Exception::Dom("InvalidStateError", ak::Utf16String::from_utf8("The access handle is closed."))
}

impl FileSystemSyncAccessHandle {
    pub(crate) fn new(realm: Gc<Realm>, id: u64, mode: FileSystemSyncAccessHandleMode) -> Self {
        Self {
            realm,
            id: Cell::new(Some(id)),
            file_position_cursor: Cell::new(0),
            mode,
        }
    }

    fn is_read_only(&self) -> bool {
        self.mode == FileSystemSyncAccessHandleMode::ReadOnly
    }

    // https://fs.spec.whatwg.org/#dom-filesystemsyncaccesshandle-mode
    pub(crate) fn mode(&self, _: &mut CallContext) -> WebIdlResult<FileSystemSyncAccessHandleMode> {
        Ok(self.mode)
    }

    fn request(&self, request: Request) -> super::client::Response {
        request.send(&relevant_settings_object(self.realm.global_object()))
    }

    fn open_id(&self) -> WebIdlResult<u64> {
        self.id.get().ok_or_else(closed)
    }

    // https://fs.spec.whatwg.org/#dom-filesystemsyncaccesshandle-read
    pub(crate) fn read(
        &self,
        _: &mut CallContext,
        buffer: AllowSharedBufferSource,
        options: FileSystemReadWriteOptions,
    ) -> WebIdlResult<u64> {
        // 1. If this's [[state]] is "closed", throw an "InvalidStateError" DOMException.
        let id = self.open_id()?;

        // 2. Let bufferSize be buffer's byte length.
        let buffer = BufferSource::from(buffer);
        let extent = buffer.extent();
        let buffer_size = if extent.buffer.is_detached() || extent.is_out_of_bounds {
            0
        } else {
            extent.byte_length
        };

        // 3. Let fileContents be this's [[file]]'s binary data.
        // 4. Let fileSize be fileContents's length.
        // 5. Let readStart be options["at"] if options["at"] exists; otherwise this's file position cursor.
        let read_start = options.at.unwrap_or(self.file_position_cursor.get());

        // 6. If the underlying file system does not support reading from a file offset of readStart, throw a TypeError.
        // 7. If readStart is larger than fileSize: set this's file position cursor to fileSize and return 0.
        // 8.-13. Read up to bufferSize bytes from readStart into buffer.
        let mut response = self
            .request(Request::new(Operation::AccessRead).u64(id).u64(read_start).u64(buffer_size as u64))
            .ok()
            .map_err(Status::exception)?;
        let bytes = response.read_bytes();
        let read_bytes = bytes.len().min(buffer_size);
        if read_bytes > 0 {
            // SAFETY: The buffer is not detached and holds buffer_size bytes from its byte offset, of which only the
            //         first read_bytes are written; nothing runs script or allocates meanwhile.
            unsafe {
                let destination = extent.buffer.with_data_block(|data_block| data_block.data_at(extent.byte_offset));
                core::ptr::copy_nonoverlapping(bytes.as_ptr(), destination, read_bytes);
            }
        }

        // 14. Set this's file position cursor to readStart + bytesRead.
        self.file_position_cursor.set(read_start + read_bytes as u64);

        // 15. Return bytesRead.
        Ok(read_bytes as u64)
    }

    // https://fs.spec.whatwg.org/#dom-filesystemsyncaccesshandle-write
    pub(crate) fn write(
        &self,
        _: &mut CallContext,
        buffer: AllowSharedBufferSource,
        options: FileSystemReadWriteOptions,
    ) -> WebIdlResult<u64> {
        // 1. If this's [[state]] is "closed", throw an "InvalidStateError" DOMException.
        let id = self.open_id()?;
        if self.is_read_only() {
            return Err(Status::NoModificationAllowed.exception());
        }

        // 2. Let writePosition be options["at"] if options["at"] exists; otherwise this's file position cursor.
        let write_position = options.at.unwrap_or(self.file_position_cursor.get());

        // 3.-10. Write the bytes of buffer at writePosition, extending the file with zeros if it is shorter. If that
        //        exceeds the quota, throw a "QuotaExceededError" DOMException.
        let buffer = BufferSource::from(buffer);
        // SAFETY: Copying the bytes neither runs script nor allocates a cell.
        let bytes = unsafe { buffer.with_bytes(<[u8]>::to_vec) };
        let mut response = self
            .request(Request::new(Operation::AccessWrite).u64(id).u64(write_position).bytes(&bytes))
            .ok()
            .map_err(Status::exception)?;
        let written = response.read_u64();

        // 11. Set this's file position cursor to writePosition + bytesWritten.
        self.file_position_cursor.set(write_position + written);

        // 12. Return bytesWritten.
        Ok(written)
    }

    // https://fs.spec.whatwg.org/#dom-filesystemsyncaccesshandle-truncate
    pub(crate) fn truncate(&self, _: &mut CallContext, new_size: u64) -> WebIdlResult<()> {
        // 1. If this's [[state]] is "closed", throw an "InvalidStateError" DOMException.
        let id = self.open_id()?;
        if self.is_read_only() {
            return Err(Status::NoModificationAllowed.exception());
        }

        // 2.-5. Truncate or extend the file to newSize, throwing a "QuotaExceededError" DOMException if the quota does
        //       not allow it.
        self.request(Request::new(Operation::AccessTruncate).u64(id).u64(new_size))
            .ok()
            .map_err(Status::exception)?;

        // 6. If this's file position cursor is greater than newSize, then set file position cursor to newSize.
        if self.file_position_cursor.get() > new_size {
            self.file_position_cursor.set(new_size);
        }
        Ok(())
    }

    // https://fs.spec.whatwg.org/#dom-filesystemsyncaccesshandle-getsize
    pub(crate) fn get_size(&self, _: &mut CallContext) -> WebIdlResult<u64> {
        // 1. If this's [[state]] is "closed", throw an "InvalidStateError" DOMException.
        let id = self.open_id()?;

        // 2. Return this's [[file]]'s binary data's length.
        let mut response = self
            .request(Request::new(Operation::AccessGetSize).u64(id))
            .ok()
            .map_err(Status::exception)?;
        Ok(response.read_u64())
    }

    // https://fs.spec.whatwg.org/#dom-filesystemsyncaccesshandle-flush
    pub(crate) fn flush(&self, _: &mut CallContext) -> WebIdlResult<()> {
        // 1. If this's [[state]] is "closed", throw an "InvalidStateError" DOMException.
        let id = self.open_id()?;

        // 2. Attempt to flush the changes to this's [[file]] to the file system entry.
        self.request(Request::new(Operation::AccessFlush).u64(id))
            .ok()
            .map_err(Status::exception)?;
        Ok(())
    }

    // https://fs.spec.whatwg.org/#dom-filesystemsyncaccesshandle-close
    pub(crate) fn close(&self, _: &mut CallContext) -> WebIdlResult<()> {
        // 1. If this's [[state]] is "closed", return.
        let Some(id) = self.id.take() else {
            return Ok(());
        };

        // 2. Set this's [[state]] to "closed".
        // 3. Set lockReleased to false.
        // 4. Let file be this's [[file]].
        // 5. Enqueue the following steps to the file system queue: release the lock on file.
        // 6. Pause until lockReleased is true.
        let _ = self.request(Request::new(Operation::AccessClose).u64(id));
        Ok(())
    }
}
