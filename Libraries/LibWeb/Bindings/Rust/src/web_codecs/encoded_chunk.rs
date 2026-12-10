/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! The steps EncodedVideoChunk and EncodedAudioChunk share: their construction from an init dictionary, whose
//! transfer list detaches its buffers, and copyTo().

use ak::Utf16String;
use libjs_rust::api::{ArrayBuffer, Gc, MarkedVec, Vm, detach_array_buffer};

use crate::bindings::conversions::BufferSource;
use crate::bindings::structured_data::{SerializationReader, SerializationWriter};
use crate::web_codecs::byte_codec::{ByteReader, ByteWriter};
use crate::bindings::{Exception, WebIdlResult};
use crate::webidl::buffers::AllowSharedBufferSource;

pub(crate) fn data_clone_error(message: &str) -> Exception {
    Exception::Dom("DataCloneError", Utf16String::from_utf8(message))
}

/// Steps 1, 2 and 4 to 6 of the constructors: checks the transfer list, copies the data of the chunk, and detaches
/// every buffer of the transfer list.
/// https://w3c.github.io/webcodecs/#dom-encodedvideochunk-encodedvideochunk
pub(crate) fn take_chunk_data(
    vm: &Vm,
    data: AllowSharedBufferSource,
    transfer: &MarkedVec<'_, Gc<ArrayBuffer>>,
) -> WebIdlResult<Vec<u8>> {
    let transfer: Vec<Gc<ArrayBuffer>> = (0..transfer.len()).filter_map(|index| transfer.get(index)).collect();

    // 1. If init.transfer contains more than one reference to the same ArrayBuffer, then throw a DataCloneError
    //    DOMException.
    for (index, buffer) in transfer.iter().enumerate() {
        if transfer[..index].contains(buffer) {
            return Err(data_clone_error("The transfer list names an ArrayBuffer twice"));
        }
    }

    // 2. For each transferable in init.transfer:
    //     1. If transferable.[[Detached]] is true, then throw a DataCloneError DOMException.
    if transfer.iter().any(|buffer| buffer.is_detached()) {
        return Err(data_clone_error("The transfer list names a detached ArrayBuffer"));
    }

    // 4. If init.transfer contains an ArrayBuffer referenced by init.data the User Agent MAY choose to:
    //     1. Let resource be a new media resource referencing sample data in init.data.
    //    Otherwise:
    //     1. Assign a copy of init.data to [[internal data]].
    // NB: The chunk always takes a copy, which step 6 then leaves as the only holder of the bytes.
    let source = BufferSource::from(data);
    // SAFETY: Copying runs no script and allocates no cell, so nothing detaches or resizes the buffer meanwhile.
    let bytes = unsafe { source.with_bytes(<[u8]>::to_vec) };

    // 5. Let transferList be init.transfer.
    // 6. For each transferable in transferList:
    //     1. Perform DetachArrayBuffer on transferable.
    for buffer in transfer {
        detach_array_buffer(vm, buffer, None)?;
    }

    Ok(bytes)
}

/// The copyTo() steps of an encoded chunk whose internal data is `data`.
/// https://w3c.github.io/webcodecs/#dom-encodedvideochunk-copyto
pub(crate) fn copy_chunk_data_to(data: &[u8], destination: AllowSharedBufferSource) -> WebIdlResult<()> {
    let destination = BufferSource::from(destination);
    let extent = destination.extent();
    let destination_length = if extent.buffer.is_detached() || extent.is_out_of_bounds {
        0
    } else {
        extent.byte_length
    };

    // 1. If the [[byte length]] of this EncodedVideoChunk is greater than in destination, throw a TypeError.
    if data.len() > destination_length {
        return Err(Exception::type_error("The destination is smaller than the chunk"));
    }

    // 2. Copy the [[internal data]] into destination.
    if !data.is_empty() {
        // SAFETY: The destination is attached and holds at least data.len() bytes from its byte offset; nothing runs
        //         script or allocates meanwhile.
        unsafe {
            let target = extent.buffer.with_data_block(|data_block| data_block.data_at(extent.byte_offset));
            core::ptr::copy_nonoverlapping(data.as_ptr(), target, data.len());
        }
    }
    Ok(())
}

/// The internal slots of an encoded chunk, as its serialization steps write them: [[type]] as 0 for "key" and 1 for
/// "delta", [[timestamp]], [[duration]] and [[internal data]].
pub(crate) struct SerializedChunk {
    pub(crate) is_delta: bool,
    pub(crate) timestamp: i64,
    pub(crate) duration: Option<u64>,
    pub(crate) data: Box<[u8]>,
}

/// https://w3c.github.io/webcodecs/#encodedvideochunk-transfer-serialization
pub(crate) fn serialize_chunk(
    serialized: &mut SerializationWriter,
    for_storage: bool,
    chunk: SerializedChunkRef<'_>,
) -> WebIdlResult<()> {
    // 1. If forStorage is true, throw a DataCloneError.
    if for_storage {
        return Err(data_clone_error("An encoded chunk cannot be stored"));
    }
    // 2. For each EncodedVideoChunk internal slot in value, assign the value of each internal slot to a field in
    //    serialized with the same name as the internal slot.
    let mut writer = ByteWriter::default();
    writer.u8(u8::from(chunk.is_delta));
    writer.i64(chunk.timestamp);
    writer.u8(u8::from(chunk.duration.is_some()));
    writer.u64(chunk.duration.unwrap_or(0));
    writer.bytes(chunk.data);
    serialized.write_bytes(&writer.bytes);
    Ok(())
}

/// The internal slots of a chunk that is serialized.
pub(crate) struct SerializedChunkRef<'a> {
    pub(crate) is_delta: bool,
    pub(crate) timestamp: i64,
    pub(crate) duration: Option<u64>,
    pub(crate) data: &'a [u8],
}

/// https://w3c.github.io/webcodecs/#encodedvideochunk-transfer-serialization
pub(crate) fn deserialize_chunk(serialized: &mut SerializationReader) -> WebIdlResult<SerializedChunk> {
    // 1. For all named fields in serialized, assign the value of each named field to the EncodedVideoChunk internal
    //    slot in value with the same name as the named field.
    let bytes = serialized.read_bytes()?;
    let mut reader = ByteReader::new(&bytes);
    let chunk = (|| {
        let is_delta = match reader.u8()? {
            0 => false,
            1 => true,
            _ => return None,
        };
        let timestamp = reader.i64()?;
        let has_duration = reader.u8()? != 0;
        let duration = reader.u64()?;
        Some(SerializedChunk {
            is_delta,
            timestamp,
            duration: has_duration.then_some(duration),
            data: Box::from(reader.bytes()?),
        })
    })();
    chunk.ok_or_else(|| data_clone_error("The encoded chunk cannot be read"))
}
