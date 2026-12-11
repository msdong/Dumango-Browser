/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! EncodedAudioChunk, https://w3c.github.io/webcodecs/#encodedaudiochunk-interface

use libjs_rust::api::{ArrayBuffer, Gc, MarkedVec, Trace};

use crate::bindings::interface::Wrappable;
use crate::bindings::structured_data::{Serializable, SerializationReader, SerializationWriter};
use crate::bindings::{CallContext, WebIdlResult};
use crate::web_codecs::encoded_chunk::{
    SerializedChunkRef, copy_chunk_data_to, deserialize_chunk, serialize_chunk, take_chunk_data,
};
use crate::webidl::buffers::AllowSharedBufferSource;

/// The enumeration EncodedAudioChunkType of WebCodecs/EncodedAudioChunk.idl.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub(crate) enum EncodedAudioChunkType {
    Key,
    Delta,
}

/// The dictionary EncodedAudioChunkInit of WebCodecs/EncodedAudioChunk.idl, whose members the bindings convert.
pub(crate) struct EncodedAudioChunkInit<'vm> {
    pub(crate) r#type: EncodedAudioChunkType,
    pub(crate) timestamp: i64,
    pub(crate) duration: Option<u64>,
    pub(crate) data: AllowSharedBufferSource,
    pub(crate) transfer: MarkedVec<'vm, Gc<ArrayBuffer>>,
}

#[derive(Trace)]
#[gc(crate = libjs_rust)]
pub(crate) struct EncodedAudioChunk {
    #[gc(untraced)]
    r#type: EncodedAudioChunkType,
    #[gc(untraced)]
    timestamp: i64,
    #[gc(untraced)]
    duration: Option<u64>,
    /// [[internal data]]: the encoded bytes, which never change.
    #[gc(untraced)]
    data: Box<[u8]>,
}

impl Wrappable for EncodedAudioChunk {}

impl EncodedAudioChunk {
    /// [[internal data]], which a decoder decodes.
    pub(crate) fn data(&self) -> &[u8] {
        &self.data
    }

    pub(crate) fn timestamp_value(&self) -> i64 {
        self.timestamp
    }

    pub(crate) fn duration_value(&self) -> Option<u64> {
        self.duration
    }

    /// A chunk that an encoder output.
    pub(crate) fn from_encoded(is_key: bool, timestamp: i64, duration: Option<u64>, data: Box<[u8]>) -> Self {
        Self {
            r#type: if is_key { EncodedAudioChunkType::Key } else { EncodedAudioChunkType::Delta },
            timestamp,
            duration,
            data,
        }
    }

    pub(crate) fn is_key(&self) -> bool {
        self.r#type == EncodedAudioChunkType::Key
    }

    // https://w3c.github.io/webcodecs/#dom-encodedaudiochunk-encodedaudiochunk
    pub(crate) fn construct(cx: &mut CallContext, init: EncodedAudioChunkInit<'_>) -> WebIdlResult<Self> {
        // 1.-2. and 4.-6. Check the transfer list, take the data, and detach the transferred buffers.
        let data = take_chunk_data(cx.vm(), init.data, &init.transfer)?;

        // 3. Let chunk be a new EncodedAudioChunk object, initialized as follows
        //     1. Assign init.type to [[type]].
        //     2. Assign init.timestamp to [[timestamp]].
        //     3. If init.duration exists, assign it to [[duration]], or assign null otherwise.
        //     4. Assign init.data.byteLength to [[byte length]];
        // 7. Return chunk.
        Ok(Self {
            r#type: init.r#type,
            timestamp: init.timestamp,
            duration: init.duration,
            data: data.into_boxed_slice(),
        })
    }


    // https://w3c.github.io/webcodecs/#dom-encodedaudiochunk-type
    pub(crate) fn r#type(&self, _: &mut CallContext) -> WebIdlResult<EncodedAudioChunkType> {
        Ok(self.r#type)
    }

    // https://w3c.github.io/webcodecs/#dom-encodedaudiochunk-timestamp
    pub(crate) fn timestamp(&self, _: &mut CallContext) -> WebIdlResult<i64> {
        Ok(self.timestamp)
    }

    // https://w3c.github.io/webcodecs/#dom-encodedaudiochunk-duration
    pub(crate) fn duration(&self, _: &mut CallContext) -> WebIdlResult<Option<u64>> {
        Ok(self.duration)
    }

    // https://w3c.github.io/webcodecs/#dom-encodedaudiochunk-bytelength
    pub(crate) fn byte_length(&self, _: &mut CallContext) -> WebIdlResult<u32> {
        Ok(u32::try_from(self.data.len()).unwrap_or(u32::MAX))
    }

    // https://w3c.github.io/webcodecs/#dom-encodedaudiochunk-copyto
    pub(crate) fn copy_to(&self, _: &mut CallContext, destination: AllowSharedBufferSource) -> WebIdlResult<()> {
        copy_chunk_data_to(&self.data, destination)
    }
}

impl Serializable for EncodedAudioChunk {
    /// https://w3c.github.io/webcodecs/#encodedaudiochunk-transfer-serialization
    fn serialization_steps(
        &self,
        _: &mut CallContext,
        serialized: &mut SerializationWriter,
        for_storage: bool,
    ) -> WebIdlResult<()> {
        serialize_chunk(
            serialized,
            for_storage,
            SerializedChunkRef {
                is_delta: self.r#type == EncodedAudioChunkType::Delta,
                timestamp: self.timestamp,
                duration: self.duration,
                data: &self.data,
            },
        )
    }

    /// https://w3c.github.io/webcodecs/#encodedaudiochunk-transfer-serialization
    fn deserialization_steps(_: &mut CallContext, serialized: &mut SerializationReader) -> WebIdlResult<Self> {
        let chunk = deserialize_chunk(serialized)?;
        Ok(Self {
            r#type: if chunk.is_delta { EncodedAudioChunkType::Delta } else { EncodedAudioChunkType::Key },
            timestamp: chunk.timestamp,
            duration: chunk.duration,
            data: chunk.data,
        })
    }
}
