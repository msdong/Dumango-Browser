/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! FileSystemHandle, https://fs.spec.whatwg.org/#api-filesystemhandle
//!
//! A handle is a file system locator: the kind of its entry and the path from the root of the origin private file
//! system of its storage key. The browser process keeps the entries, so a handle stays valid as a path, as the
//! specification says, and an entry that went away is reported as not found.

use core::cell::RefCell;
use core::ops::Deref;

use ak::Utf16String;
use libjs_rust::api::{Gc, Realm, Trace, Value, Vm};

use super::client::{Operation, Request, Status};
use super::file_system_directory_handle::{FileSystemDirectoryHandle, FileSystemRemoveOptions};
use super::file_system_file_handle::FileSystemFileHandle;
use crate::bindings::conversions::UsvString;
use crate::bindings::environment_settings_object::{CppEnvironmentSettingsObject, relevant_settings_object};
use crate::bindings::interface::{Inherits, Ref, Wrappable, allocate, with_temporary_execution_context_and_callbacks, wrap};
use crate::bindings::promise::{
    TaskSource, WebIdlPromise, create_promise, promise_realm, queue_a_global_task, reject_promise_with_exception,
    resolve_promise,
};
use crate::bindings::structured_data::{SerializationReader, SerializationWriter};
use crate::bindings::{CallContext, Exception, WebIdlResult};

/// The enumeration FileSystemHandleKind of FileSystem/FileSystemHandle.idl.
#[derive(Clone, Copy, PartialEq, Eq)]
pub(crate) enum FileSystemHandleKind {
    File,
    Directory,
}

/// The union (FileSystemDirectoryHandle or USVString) of FileSystem/FileSystemHandle.idl.
#[derive(Clone, Trace)]
#[gc(crate = libjs_rust)]
pub(crate) enum FileSystemDirectoryHandleOrUSVString {
    FileSystemDirectoryHandle(Ref<FileSystemDirectoryHandle>),
    USVString(#[gc(untraced)] UsvString),
}

/// An object of FileSystemHandle or of an interface that inherits from it.
#[derive(Clone, Trace)]
#[gc(crate = libjs_rust)]
pub(crate) enum AnyFileSystemHandle {
    FileSystemHandle(Ref<FileSystemHandle>),
    FileSystemFileHandle(Ref<FileSystemFileHandle>),
    FileSystemDirectoryHandle(Ref<FileSystemDirectoryHandle>),
}

impl Deref for AnyFileSystemHandle {
    type Target = FileSystemHandle;

    fn deref(&self) -> &FileSystemHandle {
        match self {
            Self::FileSystemHandle(handle) => handle,
            Self::FileSystemFileHandle(handle) => {
                let handle: &FileSystemFileHandle = handle;
                handle.parent()
            }
            Self::FileSystemDirectoryHandle(handle) => {
                let handle: &FileSystemDirectoryHandle = handle;
                handle.parent()
            }
        }
    }
}

// https://fs.spec.whatwg.org/#filesystemhandle
#[derive(Trace)]
#[gc(crate = libjs_rust)]
pub(crate) struct FileSystemHandle {
    realm: Gc<Realm>,
    #[gc(untraced)]
    kind: FileSystemHandleKind,
    // https://fs.spec.whatwg.org/#filesystemhandle-locator
    // The path of the locator, from the root of the file system. The root itself has the empty path.
    #[gc(untraced)]
    path: RefCell<Vec<String>>,
}

impl Wrappable for FileSystemHandle {
    fn relevant_realm(&self) -> Option<Gc<Realm>> {
        Some(self.realm)
    }
}

/// What a promise of the file system is settled with, in a task once the browser process answered.
#[derive(Clone, Trace)]
#[gc(crate = libjs_rust)]
pub(crate) enum Outcome {
    Value(Value),
    Rejected(#[gc(untraced)] Status),
    TypeError(#[gc(untraced)] &'static str),
}

/// Settles the promise in a task on the storage task source of the realm's global object, as the steps of the
/// specification do once the file system queue ran them.
pub(crate) fn settle(vm: &Vm, realm: Gc<Realm>, promise: WebIdlPromise, outcome: Outcome) {
    queue_a_global_task(vm, realm.global_object(), TaskSource::Storage, (promise, outcome), |vm, (promise, outcome)| {
        with_temporary_execution_context_and_callbacks(promise_realm(promise), || match outcome {
            Outcome::Value(value) => resolve_promise(vm, promise, value),
            Outcome::Rejected(status) => reject_promise_with_exception(vm, promise, status.exception()),
            Outcome::TypeError(message) => reject_promise_with_exception(vm, promise, Exception::type_error(message)),
        });
    });
}

/// A new promise of the realm that a task settles with the outcome.
pub(crate) fn settled_promise(vm: &Vm, realm: Gc<Realm>, outcome: Outcome) -> WebIdlPromise {
    let promise = create_promise(vm, realm);
    settle(vm, realm, promise, outcome);
    promise
}

/// https://fs.spec.whatwg.org/#valid-file-name
pub(crate) fn is_valid_file_name(name: &str) -> bool {
    // A valid file name is a string that is not an empty string, is not equal to "." or "..", and does not contain
    // '/' or any other character used as path separator on the underlying platform.
    // NB: '\\' is refused on every platform alike, so that a site behaves the same on Linux and Windows.
    !name.is_empty() && name != "." && name != ".." && !name.contains('/') && !name.contains('\\')
}

pub(crate) fn new_file_handle(cx: &CallContext, path: Vec<String>) -> Value {
    let realm = cx.realm();
    let handle = allocate(cx.vm(), |_| FileSystemFileHandle::new(FileSystemHandle::new(realm, FileSystemHandleKind::File, path)));
    Value::from_object(wrap(cx, handle))
}

pub(crate) fn new_directory_handle(cx: &CallContext, path: Vec<String>) -> Value {
    let realm = cx.realm();
    let handle = allocate(cx.vm(), |_| {
        FileSystemDirectoryHandle::new(FileSystemHandle::new(realm, FileSystemHandleKind::Directory, path))
    });
    Value::from_object(wrap(cx, handle))
}

impl FileSystemHandle {
    pub(crate) fn new(realm: Gc<Realm>, kind: FileSystemHandleKind, path: Vec<String>) -> Self {
        Self {
            realm,
            kind,
            path: RefCell::new(path),
        }
    }

    pub(crate) fn realm(&self) -> Gc<Realm> {
        self.realm
    }

    pub(crate) fn path(&self) -> Vec<String> {
        self.path.borrow().clone()
    }

    pub(crate) fn name_string(&self) -> String {
        self.path.borrow().last().cloned().unwrap_or_default()
    }

    /// The environment whose storage key the browser process obtains for the requests of the handle.
    pub(crate) fn environment(&self) -> CppEnvironmentSettingsObject {
        relevant_settings_object(self.realm.global_object())
    }

    // https://fs.spec.whatwg.org/#dom-filesystemhandle-kind
    pub(crate) fn kind(&self, _: &mut CallContext) -> WebIdlResult<FileSystemHandleKind> {
        // The kind getter steps are to return this's locator's kind.
        Ok(self.kind)
    }

    // https://fs.spec.whatwg.org/#dom-filesystemhandle-name
    pub(crate) fn name(&self, _: &mut CallContext) -> WebIdlResult<UsvString> {
        // The name getter steps are to return the last item (a string) of this's locator's path.
        Ok(UsvString::from_utf8(&self.name_string()))
    }

    // https://fs.spec.whatwg.org/#dom-filesystemhandle-issameentry
    pub(crate) fn is_same_entry(&self, cx: &mut CallContext, other: AnyFileSystemHandle) -> WebIdlResult<WebIdlPromise> {
        // 1. Let realm be this's relevant Realm.
        // 2. Let p be a new promise in realm.
        // 3. Enqueue the following steps to the file system queue:
        //     1. If this's locator is the same locator as handle's locator as defined by the same locator, resolve p
        //        with true.
        //     2. Otherwise, resolve p with false.
        // 4. Return p.
        let same = self.kind == other.kind && *self.path.borrow() == *other.path.borrow();
        Ok(settled_promise(cx.vm(), cx.realm(), Outcome::Value(Value::from_bool(same))))
    }

    // https://github.com/whatwg/fs/pull/10
    pub(crate) fn r#move(
        &self,
        cx: &mut CallContext,
        destination_or_name: FileSystemDirectoryHandleOrUSVString,
        new_entry_name: Option<UsvString>,
    ) -> WebIdlResult<WebIdlPromise> {
        let path = self.path();
        let (destination, name) = match destination_or_name {
            FileSystemDirectoryHandleOrUSVString::USVString(name) => {
                if new_entry_name.is_some() {
                    return Err(Exception::type_error("A new name alone takes no second name."));
                }
                (path[..path.len().saturating_sub(1)].to_vec(), name.to_utf8())
            }
            FileSystemDirectoryHandleOrUSVString::FileSystemDirectoryHandle(directory) => {
                let name = new_entry_name.map_or_else(|| self.name_string(), |name| name.to_utf8());
                (directory.parent().path(), name)
            }
        };
        if !is_valid_file_name(&name) {
            return Ok(settled_promise(cx.vm(), cx.realm(), Outcome::TypeError("The name is not a valid file name.")));
        }
        let response = Request::new(Operation::Move)
            .path(&path)
            .path(&destination)
            .string(&name)
            .send(&self.environment());
        if !response.is_ok() {
            return Ok(settled_promise(cx.vm(), cx.realm(), Outcome::Rejected(response.status)));
        }
        // The locator of the handle follows its entry to the new place.
        let mut new_path = destination;
        new_path.push(name);
        *self.path.borrow_mut() = new_path;
        Ok(settled_promise(cx.vm(), cx.realm(), Outcome::Value(Value::UNDEFINED)))
    }

    // https://fs.spec.whatwg.org/#dom-filesystemhandle-remove
    pub(crate) fn remove(&self, cx: &mut CallContext, options: FileSystemRemoveOptions) -> WebIdlResult<WebIdlPromise> {
        let path = self.path();
        let (parent, name) = match path.split_last() {
            Some((name, parent)) => (parent.to_vec(), name.clone()),
            None => (Vec::new(), String::new()),
        };
        let response = Request::new(Operation::RemoveEntry)
            .path(&parent)
            .string(&name)
            .bool(options.recursive)
            .send(&self.environment());
        let outcome = if response.is_ok() {
            Outcome::Value(Value::UNDEFINED)
        } else {
            Outcome::Rejected(response.status)
        };
        Ok(settled_promise(cx.vm(), cx.realm(), outcome))
    }

    /// Writes the locator, https://fs.spec.whatwg.org/#ref-for-serialization-steps
    pub(crate) fn serialize(&self, serialized: &mut SerializationWriter) {
        // NB: No name contains '/', so the path is one string.
        serialized.write_utf16_string(&Utf16String::from_utf8(&self.path.borrow().join("/")));
    }

    /// Reads the locator, https://fs.spec.whatwg.org/#ref-for-deserialization-steps
    pub(crate) fn deserialize(cx: &CallContext, kind: FileSystemHandleKind, serialized: &mut SerializationReader) -> WebIdlResult<Self> {
        let path = UsvString::from_utf16_string(&serialized.read_utf16_string()?).to_utf8();
        let path = if path.is_empty() {
            Vec::new()
        } else {
            path.split('/').map(str::to_owned).collect()
        };
        Ok(Self::new(cx.realm(), kind, path))
    }
}

impl crate::bindings::structured_data::Serializable for FileSystemHandle {
    fn serialization_steps(
        &self,
        _: &mut CallContext,
        serialized: &mut SerializationWriter,
        _for_storage: bool,
    ) -> WebIdlResult<()> {
        serialized.write_u8(u8::from(self.kind == FileSystemHandleKind::Directory));
        self.serialize(serialized);
        Ok(())
    }

    fn deserialization_steps(cx: &mut CallContext, serialized: &mut SerializationReader) -> WebIdlResult<Self> {
        let kind = if serialized.read_u8()? == 1 {
            FileSystemHandleKind::Directory
        } else {
            FileSystemHandleKind::File
        };
        Self::deserialize(cx, kind, serialized)
    }
}
