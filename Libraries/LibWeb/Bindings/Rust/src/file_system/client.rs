/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! The requests of the origin private file system, which the browser process answers. Libraries/LibWebView/
//! FileSystemStore.cpp reads them and writes the responses the same way: little-endian numbers, strings as their
//! length and UTF-8 bytes, paths as their count of names, byte sequences as their length and bytes.

use core::ffi::c_void;

use crate::bindings::Exception;
use crate::bindings::environment_settings_object::CppEnvironmentSettingsObject;

unsafe extern "C" {
    fn web_file_system_request(
        environment: *mut c_void,
        request: *const u8,
        request_size: usize,
        response: *mut c_void,
        append_response: unsafe extern "C" fn(*mut c_void, *const u8, usize),
    ) -> bool;
}

#[derive(Clone, Copy)]
#[repr(u8)]
pub(crate) enum Operation {
    GetDirectoryHandle = 1,
    GetFileHandle = 2,
    RemoveEntry = 3,
    List = 4,
    GetFile = 5,
    Move = 6,
    OpenWritable = 7,
    WritableWrite = 8,
    WritableTruncate = 9,
    WritableClose = 10,
    OpenAccessHandle = 11,
    AccessRead = 12,
    AccessWrite = 13,
    AccessTruncate = 14,
    AccessGetSize = 15,
    AccessFlush = 16,
    AccessClose = 17,
    GetEntryKind = 18,
}

/// What the browser process answered.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub(crate) enum Status {
    Ok,
    NotFound,
    TypeMismatch,
    InvalidModification,
    NoModificationAllowed,
    QuotaExceeded,
    InvalidState,
    Unavailable,
    InvalidName,
    Failed,
}

impl Status {
    fn from_u8(value: u8) -> Self {
        match value {
            0 => Self::Ok,
            1 => Self::NotFound,
            2 => Self::TypeMismatch,
            3 => Self::InvalidModification,
            4 => Self::NoModificationAllowed,
            5 => Self::QuotaExceeded,
            6 => Self::InvalidState,
            7 => Self::Unavailable,
            8 => Self::InvalidName,
            _ => Self::Failed,
        }
    }

    /// The exception that a promise is rejected with or a method throws for the status.
    pub(crate) fn exception(self) -> Exception {
        let (name, message) = match self {
            Self::Ok | Self::Failed => ("UnknownError", "The file system operation failed."),
            Self::NotFound => ("NotFoundError", "A requested file or directory could not be found."),
            Self::TypeMismatch => ("TypeMismatchError", "The path is of a file where a directory is expected, or the other way round."),
            Self::InvalidModification => ("InvalidModificationError", "The directory is not empty, or the entry cannot move there."),
            Self::NoModificationAllowed => ("NoModificationAllowedError", "The file is locked by another stream or access handle."),
            Self::QuotaExceeded => ("QuotaExceededError", "The storage quota of the site is exhausted."),
            Self::InvalidState => ("InvalidStateError", "The stream or access handle is closed."),
            Self::Unavailable => ("SecurityError", "The origin private file system is not available here."),
            Self::InvalidName => return Exception::type_error("The name is not a valid file name."),
        };
        Exception::Dom(name, ak::Utf16String::from_utf8(message))
    }
}

/// A request, as the browser process reads it.
pub(crate) struct Request(Vec<u8>);

impl Request {
    pub(crate) fn new(operation: Operation) -> Self {
        Self(vec![operation as u8])
    }

    pub(crate) fn u8(mut self, value: u8) -> Self {
        self.0.push(value);
        self
    }

    pub(crate) fn bool(self, value: bool) -> Self {
        self.u8(u8::from(value))
    }

    pub(crate) fn u64(mut self, value: u64) -> Self {
        self.0.extend_from_slice(&value.to_le_bytes());
        self
    }

    pub(crate) fn string(mut self, value: &str) -> Self {
        let length = u32::try_from(value.len()).unwrap_or(u32::MAX);
        self.0.extend_from_slice(&length.to_le_bytes());
        self.0.extend_from_slice(value.as_bytes());
        self
    }

    pub(crate) fn path(mut self, path: &[String]) -> Self {
        let count = u32::try_from(path.len()).unwrap_or(u32::MAX);
        self.0.extend_from_slice(&count.to_le_bytes());
        for name in path {
            self = self.string(name);
        }
        self
    }

    pub(crate) fn bytes(mut self, bytes: &[u8]) -> Self {
        self = self.u64(bytes.len() as u64);
        self.0.extend_from_slice(bytes);
        self
    }

    /// Sends the request over the connection of this thread, for the storage key that the browser process obtains for
    /// the environment.
    pub(crate) fn send(self, environment: &CppEnvironmentSettingsObject) -> Response {
        let mut response: Vec<u8> = Vec::new();
        // SAFETY: The environment is live, the request is lent for the call, and the response outlives it.
        let answered = unsafe {
            web_file_system_request(
                environment.as_ptr(),
                self.0.as_ptr(),
                self.0.len(),
                (&raw mut response).cast(),
                append_response,
            )
        };
        if !answered || response.is_empty() {
            return Response {
                status: Status::Unavailable,
                bytes: Vec::new(),
                offset: 0,
            };
        }
        Response {
            status: Status::from_u8(response[0]),
            bytes: response,
            offset: 1,
        }
    }
}

unsafe extern "C" fn append_response(response: *mut c_void, bytes: *const u8, size: usize) {
    if size == 0 {
        return;
    }
    // SAFETY: The response is the vector of send(), and C++ lends the bytes for the call.
    unsafe {
        (*response.cast::<Vec<u8>>()).extend_from_slice(core::slice::from_raw_parts(bytes, size));
    }
}

/// A response of the browser process.
pub(crate) struct Response {
    pub(crate) status: Status,
    bytes: Vec<u8>,
    offset: usize,
}

impl Response {
    pub(crate) fn is_ok(&self) -> bool {
        self.status == Status::Ok
    }

    /// The status as a result, for the steps that only go on when it is Ok.
    pub(crate) fn ok(self) -> Result<Self, Status> {
        if self.is_ok() { Ok(self) } else { Err(self.status) }
    }

    pub(crate) fn read_u8(&mut self) -> u8 {
        let value = self.bytes.get(self.offset).copied().unwrap_or(0);
        self.offset += 1;
        value
    }

    pub(crate) fn read_u64(&mut self) -> u64 {
        let mut value = [0u8; 8];
        if let Some(bytes) = self.bytes.get(self.offset..self.offset + 8) {
            value.copy_from_slice(bytes);
        }
        self.offset += 8;
        u64::from_le_bytes(value)
    }

    pub(crate) fn read_string(&mut self) -> String {
        let mut length = [0u8; 4];
        if let Some(bytes) = self.bytes.get(self.offset..self.offset + 4) {
            length.copy_from_slice(bytes);
        }
        self.offset += 4;
        let length = u32::from_le_bytes(length) as usize;
        let string = self
            .bytes
            .get(self.offset..self.offset + length)
            .map(|bytes| String::from_utf8_lossy(bytes).into_owned())
            .unwrap_or_default();
        self.offset += length;
        string
    }

    pub(crate) fn read_bytes(&mut self) -> Vec<u8> {
        let length = usize::try_from(self.read_u64()).unwrap_or(usize::MAX);
        let end = self.offset.saturating_add(length).min(self.bytes.len());
        let bytes = self.bytes.get(self.offset..end).map(<[u8]>::to_vec).unwrap_or_default();
        self.offset = end;
        bytes
    }
}
