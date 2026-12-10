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
use crate::bindings::{Exception, WebIdlResult};
use crate::webidl::buffers::AllowSharedBufferSource;

fn data_clone_error(message: &str) -> Exception {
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
