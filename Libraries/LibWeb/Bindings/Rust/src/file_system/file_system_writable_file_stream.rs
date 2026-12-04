/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! FileSystemWritableFileStream, https://fs.spec.whatwg.org/#api-filesystemwritablefilestream
//!
//! AD-HOC: The stream is a WritableStream whose underlying sink writes to a swap file the browser process keeps, and
//!         whose prototype is FileSystemWritableFileStream.prototype, which inherits from WritableStream.prototype and
//!         has write(), seek() and truncate(). So the stream works wherever a WritableStream does, as with pipeTo().
//!         Closing it puts the swap file in the place of the file at once; aborting it drops the swap file.

use core::cell::Cell;

use ak::Utf16String;
use libjs_rust::api::{
    EmbedderCell, EmbedderClass, EmbedderValue, Gc, Object, PrimitiveString, PropertyKey, Realm, ThrowCompletionOr,
    Trace, Value, Vm, raw_native,
};

use super::client::{Operation, Request, Status};
use crate::bindings::conversions::{UsvString, buffer_source_type_of, to_unsigned_long_long};
use crate::bindings::environment_settings_object::CppEnvironmentSettingsObject;
use crate::bindings::interface::{
    Interface, Ref, allocate, create_dictionary_object, define_operation, define_to_string_tag, implementation_if_wrapper,
    implementation_of, is_exact_wrapper,
    interface_prototype_object, set_dictionary_member, wrap,
};
use crate::bindings::promise::{
    WebIdlPromise, create_rejected_promise_from_exception, create_resolved_promise,
};
use crate::bindings::realm_data::realm_data;
use crate::bindings::{CallContext, Exception};
use crate::file_api::blob::Blob;
use crate::file_api::file::File;
use crate::bindings::interface::Inherits;
use crate::streams::writable_stream::{WritableStream, acquire_writable_stream_default_writer};
use crate::streams::writable_stream_default_writer::{
    writable_stream_default_writer_release, writable_stream_default_writer_write,
};

/// What a FileSystemWritableFileStream keeps: the writer in the browser process and the seek offset.
#[derive(Trace)]
#[gc(crate = libjs_rust)]
pub(crate) struct FileSystemWriterState {
    environment: CppEnvironmentSettingsObject,
    #[gc(untraced)]
    id: Cell<Option<u64>>,
    // https://fs.spec.whatwg.org/#filesystemwritablefilestream-seekoffset
    #[gc(untraced)]
    seek_offset: Cell<u64>,
}

static FILE_SYSTEM_WRITER_STATE_CLASS: EmbedderClass<FileSystemWriterState> = EmbedderClass::new("FileSystemWriterState");

impl EmbedderValue for FileSystemWriterState {
    const CLASS: &'static EmbedderClass<Self> = &FILE_SYSTEM_WRITER_STATE_CLASS;
}

pub(crate) type FileSystemWriterStateRef = Gc<EmbedderCell<FileSystemWriterState>>;

/// A command of a chunk written to the stream, https://fs.spec.whatwg.org/#write-a-chunk
enum Command {
    Write { position: Option<u64>, data: Vec<u8> },
    Seek(u64),
    Truncate(u64),
}

fn syntax_error(message: &str) -> Exception {
    Exception::syntax_error(Utf16String::from_utf8(message))
}

/// The bytes of a Blob or a File, if the object is one.
fn blob_bytes(object: Gc<Object>) -> Option<Vec<u8>> {
    // NB: A File is an instance of Blob too, so each is looked for as exactly itself.
    if is_exact_wrapper::<File>(object) {
        let file = implementation_of::<File>(object);
        let file: &File = &file;
        return Some(file.parent().raw_bytes().to_vec());
    }
    if is_exact_wrapper::<Blob>(object) {
        return Some(implementation_of::<Blob>(object).raw_bytes().to_vec());
    }
    None
}

/// The value converted to (BufferSource or Blob or USVString), as its bytes.
fn data_bytes(vm: &Vm, value: Value) -> ThrowCompletionOr<Vec<u8>> {
    if let Some(buffer_source) = buffer_source_type_of(value) {
        // SAFETY: Copying the bytes neither runs script nor allocates a cell.
        return Ok(unsafe { buffer_source.with_bytes(<[u8]>::to_vec) });
    }
    if value.is_object()
        && let Some(bytes) = blob_bytes(value.as_object())
    {
        return Ok(bytes);
    }
    Ok(UsvString::from_utf16_string(&value.to_utf16_string(vm)?).to_utf8().into_bytes())
}

fn optional_u64(vm: &Vm, object: Gc<Object>, name: &str) -> ThrowCompletionOr<Option<u64>> {
    let value = object.get(vm, &PropertyKey::from_utf8(name))?;
    if value.is_nullish() {
        return Ok(None);
    }
    Ok(Some(to_unsigned_long_long(vm, value)?))
}

/// The chunk converted to FileSystemWriteChunkType, https://fs.spec.whatwg.org/#write-a-chunk
fn command_of(cx: &CallContext, chunk: Value) -> Result<Command, Exception> {
    let vm = cx.vm();
    if chunk.is_object() && buffer_source_type_of(chunk).is_none() && blob_bytes(chunk.as_object()).is_none() {
        // The chunk is a WriteParams dictionary.
        let object = chunk.as_object();
        let command_type = object.get(vm, &PropertyKey::from_utf8("type"))?;
        if command_type.is_undefined() {
            return Err(Exception::type_error("WriteParams needs a type."));
        }
        let command_type = UsvString::from_utf16_string(&command_type.to_utf16_string(vm)?).to_utf8();
        let size = optional_u64(vm, object, "size")?;
        let position = optional_u64(vm, object, "position")?;
        let data = object.get(vm, &PropertyKey::from_utf8("data"))?;
        return match command_type.as_str() {
            "write" => {
                // If data is undefined, throw a "SyntaxError" DOMException; null is no data either, a TypeError.
                if data.is_undefined() {
                    return Err(syntax_error("A write command needs data."));
                }
                if data.is_nullish() {
                    return Err(Exception::type_error("The data of a write command is null."));
                }
                Ok(Command::Write {
                    position,
                    data: data_bytes(vm, data)?,
                })
            }
            "seek" => position
                .map(Command::Seek)
                .ok_or_else(|| syntax_error("A seek command needs a position.")),
            "truncate" => size
                .map(Command::Truncate)
                .ok_or_else(|| syntax_error("A truncate command needs a size.")),
            _ => Err(Exception::type_error("The type of WriteParams is not write, seek or truncate.")),
        };
    }
    Ok(Command::Write {
        position: None,
        data: data_bytes(vm, chunk)?,
    })
}

impl FileSystemWriterState {
    fn request(&self, request: Request) -> super::client::Response {
        request.send(&self.environment)
    }
}

/// The write algorithm of the stream, https://fs.spec.whatwg.org/#write-a-chunk
pub(crate) fn file_system_write_algorithm(cx: &CallContext, state: FileSystemWriterStateRef, chunk: Value) -> WebIdlPromise {
    let vm = cx.vm();
    let command = match command_of(cx, chunk) {
        Ok(command) => command,
        Err(exception) => {
            discard_writer(state);
            return create_rejected_promise_from_exception(vm, cx.realm(), exception);
        }
    };
    let Some(id) = state.id.get() else {
        return create_rejected_promise_from_exception(vm, cx.realm(), Status::InvalidState.exception());
    };

    let result = match command {
        Command::Write { position, data } => {
            // 1. If position is given, set stream's [[seekOffset]] to position.
            let write_position = position.unwrap_or(state.seek_offset.get());
            // 2.-6. Write data at the seek offset, extending the file with zeros if it is shorter, and advance the
            //       seek offset by its length. A write that exceeds the quota rejects with a "QuotaExceededError".
            let response = state.request(
                Request::new(Operation::WritableWrite)
                    .u64(id)
                    .u64(write_position)
                    .bytes(&data),
            );
            if response.is_ok() {
                state.seek_offset.set(write_position + data.len() as u64);
            }
            response.ok().map(|_| ())
        }
        Command::Seek(position) => {
            // Set stream's [[seekOffset]] to position.
            state.seek_offset.set(position);
            Ok(())
        }
        Command::Truncate(size) => {
            // Truncate or extend the file to size; if the seek offset is beyond it, set it to size.
            let response = state.request(Request::new(Operation::WritableTruncate).u64(id).u64(size));
            if response.is_ok() && state.seek_offset.get() > size {
                state.seek_offset.set(size);
            }
            response.ok().map(|_| ())
        }
    };

    match result {
        Ok(()) => create_resolved_promise(vm, cx.realm(), Value::UNDEFINED),
        Err(status) => {
            discard_writer(state);
            create_rejected_promise_from_exception(vm, cx.realm(), status.exception())
        }
    }
}

/// A rejected write errors the stream, which then neither closes nor aborts: so its swap file goes and the lock on the
/// file is released at once, as the file stays as it was.
fn discard_writer(state: FileSystemWriterStateRef) {
    if let Some(id) = state.id.take() {
        let _ = state.request(Request::new(Operation::WritableClose).u64(id).bool(false));
    }
}

/// The close algorithm of the stream: the swap file becomes the file, https://fs.spec.whatwg.org/#create-a-new-filesystemwritablefilestream
pub(crate) fn file_system_close_algorithm(cx: &CallContext, state: FileSystemWriterStateRef) -> WebIdlPromise {
    let vm = cx.vm();
    let Some(id) = state.id.take() else {
        return create_rejected_promise_from_exception(vm, cx.realm(), Status::InvalidState.exception());
    };
    let response = state.request(Request::new(Operation::WritableClose).u64(id).bool(true));
    if response.is_ok() {
        create_resolved_promise(vm, cx.realm(), Value::UNDEFINED)
    } else {
        create_rejected_promise_from_exception(vm, cx.realm(), response.status.exception())
    }
}

/// The abort algorithm of the stream: the swap file goes, and the file stays as it was.
pub(crate) fn file_system_abort_algorithm(cx: &CallContext, state: FileSystemWriterStateRef) -> WebIdlPromise {
    if let Some(id) = state.id.take() {
        let _ = state.request(Request::new(Operation::WritableClose).u64(id).bool(false));
    }
    create_resolved_promise(cx.vm(), cx.realm(), Value::UNDEFINED)
}

/// FileSystemWritableFileStream.prototype of the realm, which the first stream of the realm creates.
fn writable_file_stream_prototype(vm: &Vm, realm: Gc<Realm>) -> Gc<Object> {
    let data = realm_data(vm, realm);
    if let Some(prototype) = data.file_system_writable_file_stream_prototype.get() {
        return prototype;
    }
    let parent = interface_prototype_object(realm, WritableStream::INTERFACE_NAME);
    let prototype = Object::create(vm, realm, Some(parent));
    define_operation(vm, realm, prototype, "write", raw_native!(write_function), 1);
    define_operation(vm, realm, prototype, "seek", raw_native!(seek_function), 1);
    define_operation(vm, realm, prototype, "truncate", raw_native!(truncate_function), 1);
    define_to_string_tag(vm, prototype, "FileSystemWritableFileStream");
    data.file_system_writable_file_stream_prototype.set(Some(prototype));
    prototype
}

/// A new FileSystemWritableFileStream for the writer the browser process opened,
/// https://fs.spec.whatwg.org/#create-a-new-filesystemwritablefilestream
pub(crate) fn create_writable_file_stream(cx: &CallContext, environment: CppEnvironmentSettingsObject, id: u64) -> Value {
    let vm = cx.vm();
    let realm = cx.realm();
    let state = FILE_SYSTEM_WRITER_STATE_CLASS.allocate(vm, |_| FileSystemWriterState {
        environment,
        id: Cell::new(Some(id)),
        seek_offset: Cell::new(0),
    });
    let stream = allocate(vm, |defer_gc| WritableStream::new(defer_gc, realm));
    WritableStream::set_up_for_file_system(stream, cx, state);
    let wrapper = wrap(cx, stream);
    wrapper.set_prototype(vm, Some(writable_file_stream_prototype(vm, realm)));
    Value::from_object(wrapper)
}

/// The stream that a method of FileSystemWritableFileStream.prototype runs on.
fn this_stream(vm: &Vm) -> Option<Ref<WritableStream>> {
    let this = vm.this_value();
    if !this.is_object() {
        return None;
    }
    let stream = implementation_if_wrapper::<WritableStream>(this.as_object())?;
    stream.file_system_writer()?;
    Some(stream)
}

/// Writes the chunk through a writer of the stream, as write(), seek() and truncate() do.
fn write_through_writer(vm: &Vm, chunk: impl FnOnce(&CallContext) -> Value) -> ThrowCompletionOr<Value> {
    let realm = vm.current_realm().expect("a native function runs in a realm");
    let cx = CallContext::new(vm, realm);
    let Some(stream) = this_stream(vm) else {
        let promise = create_rejected_promise_from_exception(
            vm,
            realm,
            Exception::type_error("The object is not a FileSystemWritableFileStream."),
        );
        return Ok(Value::from_object(promise.promise().upcast::<Object>()));
    };

    // 1. Let writer be the result of getting a writer for this.
    let writer = match acquire_writable_stream_default_writer(&cx, stream) {
        Ok(writer) => writer,
        Err(exception) => {
            let promise = create_rejected_promise_from_exception(vm, realm, exception);
            return Ok(Value::from_object(promise.promise().upcast::<Object>()));
        }
    };

    // 2. Let result be ! WritableStreamDefaultWriterWrite(writer, chunk).
    let result = writable_stream_default_writer_write(vm, writer, chunk(&cx));

    // 3. Perform ! WritableStreamDefaultWriterRelease(writer).
    writable_stream_default_writer_release(vm, writer);

    // 4. Return result.
    Ok(Value::from_object(result.promise().upcast::<Object>()))
}

fn command_object(cx: &CallContext, command_type: &str, member: &str, value: Value) -> Value {
    let object = create_dictionary_object(cx);
    let command_type = Value::from_string(PrimitiveString::create(cx.vm(), Utf16String::from_utf8(command_type)));
    set_dictionary_member(cx, object, &PropertyKey::from_utf8("type"), command_type)
        .expect("defining a member of a new object does not throw");
    set_dictionary_member(cx, object, &PropertyKey::from_utf8(member), value)
        .expect("defining a member of a new object does not throw");
    Value::from_object(object)
}

// https://fs.spec.whatwg.org/#dom-filesystemwritablefilestream-write
fn write_function(vm: &Vm) -> ThrowCompletionOr<Value> {
    let data = vm.argument(0);
    write_through_writer(vm, |_| data)
}

// https://fs.spec.whatwg.org/#dom-filesystemwritablefilestream-seek
fn seek_function(vm: &Vm) -> ThrowCompletionOr<Value> {
    // NB: The position is converted to an unsigned long long first, as the bindings of the operation would.
    let position = to_unsigned_long_long(vm, vm.argument(0))?;
    write_through_writer(vm, |cx| command_object(cx, "seek", "position", Value::from_f64(position as f64)))
}

// https://fs.spec.whatwg.org/#dom-filesystemwritablefilestream-truncate
fn truncate_function(vm: &Vm) -> ThrowCompletionOr<Value> {
    let size = to_unsigned_long_long(vm, vm.argument(0))?;
    write_through_writer(vm, |cx| command_object(cx, "truncate", "size", Value::from_f64(size as f64)))
}
