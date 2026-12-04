/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! FileSystemFileHandle, https://fs.spec.whatwg.org/#api-filesystemfilehandle

use ak::Utf16String;
use libjs_rust::api::{Gc, Realm, Trace, Value};

use super::client::{Operation, Request};
use super::file_system_handle::{FileSystemHandle, FileSystemHandleKind, Outcome, settled_promise};
use super::file_system_sync_access_handle::FileSystemSyncAccessHandle;
use super::file_system_writable_file_stream::create_writable_file_stream;
use crate::bindings::interface::{Inherits, Wrappable, allocate, realm_is_window, wrap};
use crate::bindings::promise::WebIdlPromise;
use crate::bindings::structured_data::{Serializable, SerializationReader, SerializationWriter};
use crate::bindings::{CallContext, WebIdlResult};
use crate::file_api::blob::{BlobPropertyBag, EndingType};
use crate::file_api::file::{File, FilePropertyBag};

/// The enumeration FileSystemWritableFileStreamMode of FileSystem/FileSystemFileHandle.idl.
#[derive(Clone, Copy, PartialEq, Eq)]
pub(crate) enum FileSystemWritableFileStreamMode {
    Exclusive,
    Siloed,
}

/// The dictionary FileSystemCreateWritableOptions of FileSystem/FileSystemFileHandle.idl.
pub(crate) struct FileSystemCreateWritableOptions {
    pub(crate) keep_existing_data: bool,
    pub(crate) mode: FileSystemWritableFileStreamMode,
}

/// The enumeration FileSystemSyncAccessHandleMode of FileSystem/FileSystemFileHandle.idl.
#[derive(Clone, Copy, PartialEq, Eq)]
pub(crate) enum FileSystemSyncAccessHandleMode {
    Readwrite,
    ReadOnly,
    ReadwriteUnsafe,
}

/// The dictionary FileSystemCreateSyncAccessHandleOptions of FileSystem/FileSystemFileHandle.idl.
pub(crate) struct FileSystemCreateSyncAccessHandleOptions {
    pub(crate) mode: FileSystemSyncAccessHandleMode,
}

// https://fs.spec.whatwg.org/#filesystemfilehandle
#[derive(Trace)]
#[gc(crate = libjs_rust)]
pub(crate) struct FileSystemFileHandle {
    handle: FileSystemHandle,
}

impl Wrappable for FileSystemFileHandle {
    fn relevant_realm(&self) -> Option<Gc<Realm>> {
        Some(self.handle.realm())
    }
}

impl Inherits<FileSystemHandle> for FileSystemFileHandle {
    fn parent(&self) -> &FileSystemHandle {
        &self.handle
    }
}

impl FileSystemFileHandle {
    pub(crate) fn new(handle: FileSystemHandle) -> Self {
        Self { handle }
    }

    // https://fs.spec.whatwg.org/#dom-filesystemfilehandle-getfile
    pub(crate) fn get_file(&self, cx: &mut CallContext) -> WebIdlResult<WebIdlPromise> {
        // 3. Enqueue the following steps to the file system queue:
        //     1. Let entry be the result of locating an entry given locator.
        //     2. If entry is null, reject result with a "NotFoundError" DOMException and abort these steps.
        //     3. Assert: entry is a file entry.
        let mut response = Request::new(Operation::GetFile)
            .path(&self.handle.path())
            .send(&self.handle.environment());
        if !response.is_ok() {
            return Ok(settled_promise(cx.vm(), cx.realm(), Outcome::Rejected(response.status)));
        }
        let last_modified = response.read_u64() as i64;
        let bytes = response.read_bytes();

        //     4. Let f be a new File.
        //     5. Set f's snapshot state to the current state of entry.
        //     6. Set f's underlying byte sequence to a copy of entry's binary data.
        //     7. Set f's name to entry's name.
        //     8. Set f's lastModified to entry's modification timestamp.
        //     9. Set f's type to an implementation-defined value, based on for example entry's name or its file
        //        extension.
        let options = FilePropertyBag {
            parent: BlobPropertyBag {
                endings: EndingType::Transparent,
                r#type: Utf16String::default(),
            },
            last_modified: Some(last_modified),
        };
        let file = File::create(bytes, Utf16String::from_utf8(&self.handle.name_string()), &options);
        let file = allocate(cx.vm(), |_| file);

        //     10. Queue a storage task with global to resolve result with f.
        let value = Value::from_object(wrap(cx, file));
        Ok(settled_promise(cx.vm(), cx.realm(), Outcome::Value(value)))
    }

    // https://fs.spec.whatwg.org/#dom-filesystemfilehandle-createwritable
    pub(crate) fn create_writable(
        &self,
        cx: &mut CallContext,
        options: FileSystemCreateWritableOptions,
    ) -> WebIdlResult<WebIdlPromise> {
        // 4. Enqueue the following steps to the file system queue:
        //     1. Let entry be the result of locating an entry given locator; a missing one rejects with NotFoundError.
        //     2. Let lockResult be the result of taking a lock with "exclusive" or "shared" on entry; a lock that is
        //        taken rejects with NoModificationAllowedError.
        //     3. Let stream be the result of creating a new FileSystemWritableFileStream for entry in realm.
        //     4. If options["keepExistingData"] is true, set stream's buffer to a copy of entry's contents.
        let mut response = Request::new(Operation::OpenWritable)
            .path(&self.handle.path())
            .bool(options.keep_existing_data)
            .bool(options.mode == FileSystemWritableFileStreamMode::Exclusive)
            .send(&self.handle.environment());
        if !response.is_ok() {
            return Ok(settled_promise(cx.vm(), cx.realm(), Outcome::Rejected(response.status)));
        }
        let id = response.read_u64();

        //     5. Queue a storage task with global to resolve result with stream.
        let stream = create_writable_file_stream(cx, self.handle.environment(), id);
        Ok(settled_promise(cx.vm(), cx.realm(), Outcome::Value(stream)))
    }

    // https://fs.spec.whatwg.org/#dom-filesystemfilehandle-createsyncaccesshandle
    pub(crate) fn create_sync_access_handle(
        &self,
        cx: &mut CallContext,
        options: FileSystemCreateSyncAccessHandleOptions,
    ) -> WebIdlResult<WebIdlPromise> {
        // AD-HOC: The method is [Exposed=DedicatedWorker]; a window cannot wait for the file.
        if realm_is_window(cx.realm()) {
            return Ok(settled_promise(cx.vm(), cx.realm(), Outcome::TypeError("Sync access handles exist only in dedicated workers.")));
        }
        let mode = match options.mode {
            FileSystemSyncAccessHandleMode::Readwrite => 0,
            FileSystemSyncAccessHandleMode::ReadOnly => 1,
            FileSystemSyncAccessHandleMode::ReadwriteUnsafe => 2,
        };
        let mut response = Request::new(Operation::OpenAccessHandle)
            .path(&self.handle.path())
            .u8(mode)
            .send(&self.handle.environment());
        if !response.is_ok() {
            return Ok(settled_promise(cx.vm(), cx.realm(), Outcome::Rejected(response.status)));
        }
        let id = response.read_u64();
        let realm = cx.realm();
        let mode = options.mode;
        let handle = allocate(cx.vm(), |_| FileSystemSyncAccessHandle::new(realm, id, mode));
        let value = Value::from_object(wrap(cx, handle));
        Ok(settled_promise(cx.vm(), cx.realm(), Outcome::Value(value)))
    }
}

impl Serializable for FileSystemFileHandle {
    fn serialization_steps(
        &self,
        _: &mut CallContext,
        serialized: &mut SerializationWriter,
        _for_storage: bool,
    ) -> WebIdlResult<()> {
        self.handle.serialize(serialized);
        Ok(())
    }

    fn deserialization_steps(cx: &mut CallContext, serialized: &mut SerializationReader) -> WebIdlResult<Self> {
        Ok(Self::new(FileSystemHandle::deserialize(cx, FileSystemHandleKind::File, serialized)?))
    }
}
