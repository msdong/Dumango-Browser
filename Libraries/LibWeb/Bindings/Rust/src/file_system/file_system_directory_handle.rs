/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! FileSystemDirectoryHandle, https://fs.spec.whatwg.org/#api-filesystemdirectoryhandle

use core::cell::{Cell, RefCell};
use std::collections::VecDeque;

use ak::Utf16String;
use libjs_rust::api::{Gc, MarkedVec, PrimitiveString, Realm, Trace, Value};

use super::client::{Operation, Request, Status};
use super::file_system_handle::{
    AnyFileSystemHandle, FileSystemHandle, FileSystemHandleKind, Outcome, is_valid_file_name, new_directory_handle,
    new_file_handle, settled_promise,
};
use crate::bindings::async_iterable::{AsyncIterable, AsyncIterationKind, END_OF_ITERATION};
use crate::bindings::conversions::UsvString;
use crate::bindings::interface::{Inherits, Wrappable};
use crate::bindings::promise::{WebIdlPromise, create_rejected_promise_from_exception, create_resolved_promise};
use crate::bindings::structured_data::{Serializable, SerializationReader, SerializationWriter};
use crate::bindings::{CallContext, WebIdlResult};
use crate::streams::readable_stream::create_array_from_list;

/// The dictionary FileSystemGetFileOptions of FileSystem/FileSystemDirectoryHandle.idl.
pub(crate) struct FileSystemGetFileOptions {
    pub(crate) create: bool,
}

/// The dictionary FileSystemGetDirectoryOptions of FileSystem/FileSystemDirectoryHandle.idl.
pub(crate) struct FileSystemGetDirectoryOptions {
    pub(crate) create: bool,
}

/// The dictionary FileSystemRemoveOptions of FileSystem/FileSystemDirectoryHandle.idl.
pub(crate) struct FileSystemRemoveOptions {
    pub(crate) recursive: bool,
}

// https://fs.spec.whatwg.org/#filesystemdirectoryhandle
#[derive(Trace)]
#[gc(crate = libjs_rust)]
pub(crate) struct FileSystemDirectoryHandle {
    handle: FileSystemHandle,
}

impl Wrappable for FileSystemDirectoryHandle {
    fn relevant_realm(&self) -> Option<Gc<Realm>> {
        Some(self.handle.realm())
    }
}

impl Inherits<FileSystemHandle> for FileSystemDirectoryHandle {
    fn parent(&self) -> &FileSystemHandle {
        &self.handle
    }
}

/// The state of an asynchronous iterator over the entries of a directory: the entries as the browser process listed
/// them when the first next() asked.
#[derive(Trace)]
#[gc(crate = libjs_rust)]
pub(crate) struct DirectoryIteratorState {
    realm: Gc<Realm>,
    #[gc(untraced)]
    kind: AsyncIterationKind,
    #[gc(untraced)]
    path: Vec<String>,
    #[gc(untraced)]
    entries: RefCell<Option<VecDeque<(String, FileSystemHandleKind)>>>,
    #[gc(untraced)]
    error: Cell<Option<Status>>,
}

impl FileSystemDirectoryHandle {
    pub(crate) fn new(handle: FileSystemHandle) -> Self {
        Self { handle }
    }

    fn child_path(&self, name: &str) -> Vec<String> {
        let mut path = self.handle.path();
        path.push(name.to_owned());
        path
    }

    // https://fs.spec.whatwg.org/#dom-filesystemdirectoryhandle-getfilehandle
    pub(crate) fn get_file_handle(
        &self,
        cx: &mut CallContext,
        name: UsvString,
        options: FileSystemGetFileOptions,
    ) -> WebIdlResult<WebIdlPromise> {
        self.get_handle(cx, &name.to_utf8(), options.create, FileSystemHandleKind::File)
    }

    // https://fs.spec.whatwg.org/#dom-filesystemdirectoryhandle-getdirectoryhandle
    pub(crate) fn get_directory_handle(
        &self,
        cx: &mut CallContext,
        name: UsvString,
        options: FileSystemGetDirectoryOptions,
    ) -> WebIdlResult<WebIdlPromise> {
        self.get_handle(cx, &name.to_utf8(), options.create, FileSystemHandleKind::Directory)
    }

    fn get_handle(&self, cx: &CallContext, name: &str, create: bool, kind: FileSystemHandleKind) -> WebIdlResult<WebIdlPromise> {
        // 4. Enqueue the following steps to the file system queue:
        //     1. If name is not a valid file name, queue a storage task with global to reject result with a TypeError
        //        and abort these steps.
        if !is_valid_file_name(name) {
            return Ok(settled_promise(cx.vm(), cx.realm(), Outcome::TypeError("The name is not a valid file name.")));
        }

        //     2. Let entry be the result of locating an entry given locator.
        //     3. If create is true, request access and create the entry if needed; otherwise look it up. A missing
        //        entry rejects with NotFoundError, one of the other kind with TypeMismatchError.
        let operation = match kind {
            FileSystemHandleKind::File => Operation::GetFileHandle,
            FileSystemHandleKind::Directory => Operation::GetDirectoryHandle,
        };
        let response = Request::new(operation)
            .path(&self.handle.path())
            .string(name)
            .bool(create)
            .send(&self.handle.environment());
        if !response.is_ok() {
            return Ok(settled_promise(cx.vm(), cx.realm(), Outcome::Rejected(response.status)));
        }

        //     4. Resolve result with a new FileSystemFileHandle or FileSystemDirectoryHandle whose locator is the
        //        child's.
        let path = self.child_path(name);
        let handle = match kind {
            FileSystemHandleKind::File => new_file_handle(cx, path),
            FileSystemHandleKind::Directory => new_directory_handle(cx, path),
        };
        Ok(settled_promise(cx.vm(), cx.realm(), Outcome::Value(handle)))
    }

    // https://fs.spec.whatwg.org/#dom-filesystemdirectoryhandle-removeentry
    pub(crate) fn remove_entry(
        &self,
        cx: &mut CallContext,
        name: UsvString,
        options: FileSystemRemoveOptions,
    ) -> WebIdlResult<WebIdlPromise> {
        let name = name.to_utf8();
        if !is_valid_file_name(&name) {
            return Ok(settled_promise(cx.vm(), cx.realm(), Outcome::TypeError("The name is not a valid file name.")));
        }
        let response = Request::new(Operation::RemoveEntry)
            .path(&self.handle.path())
            .string(&name)
            .bool(options.recursive)
            .send(&self.handle.environment());
        let outcome = if response.is_ok() {
            Outcome::Value(Value::UNDEFINED)
        } else {
            Outcome::Rejected(response.status)
        };
        Ok(settled_promise(cx.vm(), cx.realm(), outcome))
    }

    // https://fs.spec.whatwg.org/#dom-filesystemdirectoryhandle-resolve
    pub(crate) fn resolve(&self, cx: &mut CallContext, possible_descendant: AnyFileSystemHandle) -> WebIdlResult<WebIdlPromise> {
        // 1. Let result be a new promise.
        // 2. Enqueue the following steps to the file system queue:
        //     1. If this's locator is the same locator as possibleDescendant's locator, resolve result with « ».
        //     2. If this's locator's root is not possibleDescendant's locator's root, resolve result with null.
        //     3. If possibleDescendant's path starts with this's path, resolve result with the rest of its path.
        //     4. Resolve result with null.
        let path = self.handle.path();
        let descendant = possible_descendant.path();
        let value = if descendant.len() >= path.len() && descendant[..path.len()] == path[..] {
            let vm = cx.vm();
            let names = MarkedVec::new(vm);
            for name in &descendant[path.len()..] {
                names.push(Value::from_string(PrimitiveString::create(vm, Utf16String::from_utf8(name))));
            }
            create_array_from_list(cx, &names.values())
        } else {
            Value::NULL
        };
        Ok(settled_promise(cx.vm(), cx.realm(), Outcome::Value(value)))
    }

    // https://fs.spec.whatwg.org/#ref-for-asynchronous-iterator-initialization-steps
    pub(crate) fn asynchronous_iterator_initialization_steps(
        &self,
        cx: &mut CallContext,
        kind: AsyncIterationKind,
    ) -> WebIdlResult<DirectoryIteratorState> {
        // The asynchronous iterator initialization steps for a FileSystemDirectoryHandle handle and its async iterator
        // iterator are: Set iterator's past results to an empty set.
        Ok(DirectoryIteratorState {
            realm: cx.realm(),
            kind,
            path: self.handle.path(),
            entries: RefCell::new(None),
            error: Cell::new(None),
        })
    }
}

impl AsyncIterable for FileSystemDirectoryHandle {
    type IteratorState = DirectoryIteratorState;

    // https://fs.spec.whatwg.org/#ref-for-dfn-get-the-next-iteration-result
    fn get_the_next_iteration_result(cx: &CallContext, state: &DirectoryIteratorState) -> WebIdlPromise {
        let vm = cx.vm();
        if state.entries.borrow().is_none() {
            // NB: The entries are listed once, when the first next() asks; an entry another script removes later is
            //     still returned, as a handle that reports it as not found.
            let environment = crate::bindings::environment_settings_object::relevant_settings_object(state.realm.global_object());
            let mut response = Request::new(Operation::List).path(&state.path).send(&environment);
            if response.is_ok() {
                let count = response.read_u64();
                let mut entries = VecDeque::new();
                for _ in 0..count {
                    let name = response.read_string();
                    let kind = if response.read_u8() == 1 {
                        FileSystemHandleKind::Directory
                    } else {
                        FileSystemHandleKind::File
                    };
                    entries.push_back((name, kind));
                }
                *state.entries.borrow_mut() = Some(entries);
            } else {
                state.error.set(Some(response.status));
                *state.entries.borrow_mut() = Some(VecDeque::new());
            }
        }

        if let Some(status) = state.error.take() {
            return create_rejected_promise_from_exception(vm, cx.realm(), status.exception());
        }

        let next = state.entries.borrow_mut().as_mut().and_then(VecDeque::pop_front);
        let Some((name, kind)) = next else {
            return create_resolved_promise(vm, cx.realm(), END_OF_ITERATION);
        };

        let key = Value::from_string(PrimitiveString::create(vm, Utf16String::from_utf8(&name)));
        let mut path = state.path.clone();
        path.push(name);
        let value = || match kind {
            FileSystemHandleKind::File => new_file_handle(cx, path.clone()),
            FileSystemHandleKind::Directory => new_directory_handle(cx, path.clone()),
        };
        let result = match state.kind {
            AsyncIterationKind::Key => key,
            AsyncIterationKind::Value => value(),
            AsyncIterationKind::KeyAndValue => {
                let handle = value();
                create_array_from_list(cx, &[key, handle])
            }
        };
        create_resolved_promise(vm, cx.realm(), result)
    }

    fn asynchronous_iterator_return(cx: &CallContext, _: &DirectoryIteratorState, _: Value) -> WebIdlPromise {
        create_resolved_promise(cx.vm(), cx.realm(), Value::UNDEFINED)
    }
}

impl Serializable for FileSystemDirectoryHandle {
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
        Ok(Self::new(FileSystemHandle::deserialize(cx, FileSystemHandleKind::Directory, serialized)?))
    }
}
