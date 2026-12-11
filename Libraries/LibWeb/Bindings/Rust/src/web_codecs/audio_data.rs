/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! AudioData, https://w3c.github.io/webcodecs/#audiodata-interface

use core::cell::{Cell, RefCell};
use std::rc::Rc;

use ak::Utf16String;
use libjs_rust::api::{ArrayBuffer, Gc, MarkedVec, Trace};

use crate::bindings::conversions::BufferSource;
use crate::bindings::interface::{Ref, Wrappable, allocate};
use crate::bindings::structured_data::{
    Serializable, SerializationReader, SerializationWriter, TransferDataReader, TransferDataWriter, Transferable,
};
use crate::bindings::{CallContext, Exception, WebIdlResult};
use crate::web_codecs::byte_codec::{ByteReader, ByteWriter};
use crate::web_codecs::encoded_chunk::{data_clone_error, take_chunk_data};
use crate::webidl::buffers::AllowSharedBufferSource;

/// The enumeration AudioSampleFormat of WebCodecs/AudioData.idl.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub(crate) enum AudioSampleFormat {
    U8,
    S16,
    S32,
    F32,
    U8Planar,
    S16Planar,
    S32Planar,
    F32Planar,
}

impl AudioSampleFormat {
    /// The number of bytes per sample.
    fn bytes_per_sample(self) -> usize {
        match self {
            Self::U8 | Self::U8Planar => 1,
            Self::S16 | Self::S16Planar => 2,
            Self::S32 | Self::S32Planar | Self::F32 | Self::F32Planar => 4,
        }
    }

    /// https://w3c.github.io/webcodecs/#planar
    fn is_planar(self) -> bool {
        matches!(self, Self::U8Planar | Self::S16Planar | Self::S32Planar | Self::F32Planar)
    }

    /// The sample at the byte offset, as a float from -1 to 1.
    fn read(self, bytes: &[u8], offset: usize) -> f32 {
        let at = |count: usize| &bytes[offset..offset + count];
        match self {
            Self::U8 | Self::U8Planar => (f32::from(bytes[offset]) - 128.0) / 128.0,
            Self::S16 | Self::S16Planar => f32::from(i16::from_le_bytes([at(2)[0], at(2)[1]])) / 32768.0,
            Self::S32 | Self::S32Planar => {
                let value = i32::from_le_bytes(at(4).try_into().expect("four bytes"));
                (f64::from(value) / 2_147_483_648.0) as f32
            },
            Self::F32 | Self::F32Planar => f32::from_le_bytes(at(4).try_into().expect("four bytes")),
        }
    }

    /// The float sample, clamped to -1 to 1 for an integer format, as the bytes of a sample of this format.
    fn write(self, value: f32, destination: &mut Vec<u8>) {
        let clamped = f64::from(value).clamp(-1.0, 1.0);
        match self {
            Self::U8 | Self::U8Planar => destination.push((clamped * 128.0 + 128.0).round().clamp(0.0, 255.0) as u8),
            Self::S16 | Self::S16Planar => {
                let sample = (clamped * 32768.0).round().clamp(-32768.0, 32767.0) as i16;
                destination.extend_from_slice(&sample.to_le_bytes());
            },
            Self::S32 | Self::S32Planar => {
                let sample = (clamped * 2_147_483_648.0).round().clamp(-2_147_483_648.0, 2_147_483_647.0) as i32;
                destination.extend_from_slice(&sample.to_le_bytes());
            },
            Self::F32 | Self::F32Planar => destination.extend_from_slice(&value.to_le_bytes()),
        }
    }
}

/// The dictionary AudioDataInit of WebCodecs/AudioData.idl, whose members the bindings convert.
pub(crate) struct AudioDataInit<'vm> {
    pub(crate) format: AudioSampleFormat,
    pub(crate) sample_rate: f32,
    pub(crate) number_of_frames: u32,
    pub(crate) number_of_channels: u32,
    pub(crate) timestamp: i64,
    pub(crate) data: AllowSharedBufferSource,
    pub(crate) transfer: MarkedVec<'vm, Gc<ArrayBuffer>>,
}

/// The dictionary AudioDataCopyToOptions of WebCodecs/AudioData.idl, whose members the bindings convert.
pub(crate) struct AudioDataCopyToOptions {
    pub(crate) plane_index: u32,
    pub(crate) frame_offset: u32,
    pub(crate) frame_count: Option<u32>,
    pub(crate) format: Option<AudioSampleFormat>,
}

/// The internal slots of an AudioData, which close() resets.
#[derive(Clone)]
struct AudioState {
    /// [[resource reference]]: the samples in [[format]], which is None for a closed AudioData.
    resource: Option<Rc<[u8]>>,
    format: Option<AudioSampleFormat>,
    sample_rate: f32,
    number_of_frames: u32,
    number_of_channels: u32,
    timestamp: i64,
}

#[derive(Trace)]
#[gc(crate = libjs_rust)]
pub(crate) struct AudioData {
    #[gc(untraced)]
    state: RefCell<AudioState>,
    /// [[Detached]], which close() and a transfer set.
    #[gc(untraced)]
    detached: Cell<bool>,
}

impl Wrappable for AudioData {}

fn invalid_state_error() -> Exception {
    Exception::Dom("InvalidStateError", Utf16String::from_ascii(b"The AudioData is closed"))
}

/// https://w3c.github.io/webcodecs/#valid-audiodatainit
fn is_valid_audio_data_init(init: &AudioDataInit<'_>) -> bool {
    // 1. If sampleRate less than or equal to 0, return false.
    // 2. If numberOfFrames = 0, return false.
    // 3. If numberOfChannels = 0, return false.
    if !(init.sample_rate > 0.0) || init.number_of_frames == 0 || init.number_of_channels == 0 {
        return false;
    }
    // 4. Verify data has enough data by running the following steps:
    //     1. Let totalSamples be the product of multiplying numberOfFrames by numberOfChannels.
    //     2. Let bytesPerSample be the number of bytes per sample, as defined by the format.
    //     3. Let totalSize be the product of multiplying bytesPerSample with totalSamples.
    let total_size = u64::from(init.number_of_frames)
        * u64::from(init.number_of_channels)
        * init.format.bytes_per_sample() as u64;
    //     4. Let dataSize be the size in bytes of data.
    let source = BufferSource::from(init.data);
    let extent = source.extent();
    let data_size = if extent.buffer.is_detached() || extent.is_out_of_bounds {
        0
    } else {
        extent.byte_length as u64
    };
    //     5. If dataSize is less than totalSize, return false.
    // 5. Return true.
    data_size >= total_size
}

impl AudioData {
    /// An AudioData that an AudioDecoder output, of interleaved 32-bit float samples ("f32"), as browsers hand
    /// decoded audio out.
    /// https://w3c.github.io/webcodecs/#create-audiodata
    pub(crate) fn from_decoded(
        timestamp: i64,
        sample_rate: f32,
        number_of_channels: u32,
        number_of_frames: u32,
        interleaved_samples: Vec<u8>,
    ) -> Self {
        Self::from_state(AudioState {
            resource: Some(Rc::from(interleaved_samples)),
            format: Some(AudioSampleFormat::F32),
            sample_rate,
            number_of_frames,
            number_of_channels,
            timestamp,
        })
    }

    /// What an encoder takes of an open AudioData: its sample rate, channels, frames and timestamp, and its samples as
    /// 32-bit floats, one channel after another.
    pub(crate) fn encoder_input(&self) -> Option<(f32, u32, u32, i64, Vec<f32>)> {
        let state = self.state.borrow();
        let resource = state.resource.as_ref()?;
        let format = state.format?;
        let channels = state.number_of_channels as usize;
        let frames = state.number_of_frames as usize;
        let bytes_per_sample = format.bytes_per_sample();
        let mut samples = Vec::with_capacity(channels * frames);
        for channel in 0..channels {
            for frame in 0..frames {
                let index = if format.is_planar() {
                    channel * frames + frame
                } else {
                    frame * channels + channel
                };
                let offset = index * bytes_per_sample;
                if offset + bytes_per_sample > resource.len() {
                    return None;
                }
                samples.push(format.read(resource, offset));
            }
        }
        Some((state.sample_rate, state.number_of_channels, state.number_of_frames, state.timestamp, samples))
    }

    /// Closes an AudioData that nobody took.
    pub(crate) fn discard(&self) {
        self.close_data();
    }

    fn from_state(state: AudioState) -> Self {
        Self {
            state: RefCell::new(state),
            detached: Cell::new(false),
        }
    }

    /// The internal slots of an open AudioData, or an InvalidStateError for a closed one.
    fn open_state(&self) -> WebIdlResult<AudioState> {
        let state = self.state.borrow();
        if state.resource.is_none() {
            return Err(invalid_state_error());
        }
        Ok(state.clone())
    }

    // https://w3c.github.io/webcodecs/#dom-audiodata-audiodata
    pub(crate) fn construct(cx: &mut CallContext, init: AudioDataInit<'_>) -> WebIdlResult<Self> {
        // 1. If init is not a valid AudioDataInit, throw a TypeError.
        if !is_valid_audio_data_init(&init) {
            return Err(Exception::type_error("The AudioDataInit is not valid"));
        }
        // 2.-3. If init.transfer holds a buffer twice or a detached one, throw a DataCloneError DOMException.
        // 4.8. Let resource be a media resource containing a copy of init.data.
        // 5. For each transferable in init.transfer, perform DetachArrayBuffer on transferable.
        let mut data = take_chunk_data(cx.vm(), init.data, &init.transfer)?;
        // NB: The resource holds the samples that the AudioData has, which init.data may have more bytes than.
        let total_size = init.number_of_frames as usize * init.number_of_channels as usize * init.format.bytes_per_sample();
        data.truncate(total_size);

        // 4. Let frame be a new AudioData object, initialized as follows:
        //     1. Assign false to [[Detached]].
        //     2. Assign init.format to [[format]].
        //     3. Assign init.sampleRate to [[sample rate]].
        //     4. Assign init.numberOfFrames to [[number of frames]].
        //     5. Assign init.numberOfChannels to [[number of channels]].
        //     6. Assign init.timestamp to [[timestamp]].
        //     9.-10. Assign a reference to resource to [[resource reference]].
        // 6. Return frame.
        Ok(Self::from_state(AudioState {
                resource: Some(data.into()),
                format: Some(init.format),
                sample_rate: init.sample_rate,
                number_of_frames: init.number_of_frames,
                number_of_channels: init.number_of_channels,
                timestamp: init.timestamp,
            }))
    }

    // https://w3c.github.io/webcodecs/#dom-audiodata-format
    pub(crate) fn format(&self, _: &mut CallContext) -> WebIdlResult<Option<AudioSampleFormat>> {
        Ok(self.state.borrow().format)
    }

    // https://w3c.github.io/webcodecs/#dom-audiodata-samplerate
    pub(crate) fn sample_rate(&self, _: &mut CallContext) -> WebIdlResult<f32> {
        Ok(self.state.borrow().sample_rate)
    }

    // https://w3c.github.io/webcodecs/#dom-audiodata-numberofframes
    pub(crate) fn number_of_frames(&self, _: &mut CallContext) -> WebIdlResult<u32> {
        Ok(self.state.borrow().number_of_frames)
    }

    // https://w3c.github.io/webcodecs/#dom-audiodata-numberofchannels
    pub(crate) fn number_of_channels(&self, _: &mut CallContext) -> WebIdlResult<u32> {
        Ok(self.state.borrow().number_of_channels)
    }

    // https://w3c.github.io/webcodecs/#dom-audiodata-duration
    pub(crate) fn duration(&self, _: &mut CallContext) -> WebIdlResult<u64> {
        let state = self.state.borrow();
        if state.sample_rate <= 0.0 {
            return Ok(0);
        }
        // 1. Let microsecondsPerSecond be 1,000,000.
        // 2. Let durationInSeconds be the result of dividing [[number of frames]] by [[sample rate]].
        // 3. Return the product of durationInSeconds and microsecondsPerSecond.
        let duration = f64::from(state.number_of_frames) / f64::from(state.sample_rate) * 1_000_000.0;
        Ok(duration as u64)
    }

    // https://w3c.github.io/webcodecs/#dom-audiodata-timestamp
    pub(crate) fn timestamp(&self, _: &mut CallContext) -> WebIdlResult<i64> {
        Ok(self.state.borrow().timestamp)
    }

    /// https://w3c.github.io/webcodecs/#compute-copy-element-count
    /// The number of elements to copy and the format to copy them in.
    fn compute_copy_element_count(
        state: &AudioState,
        options: &AudioDataCopyToOptions,
    ) -> WebIdlResult<(usize, AudioSampleFormat)> {
        let format = state.format.ok_or_else(invalid_state_error)?;
        // 1. Let destFormat be the value of [[format]].
        // 2. If options.format exists, assign options.format to destFormat.
        let destination_format = options.format.unwrap_or(format);
        // 3. If destFormat describes an interleaved AudioSampleFormat and options.planeIndex is greater than 0, throw
        //    a RangeError.
        if !destination_format.is_planar() && options.plane_index > 0 {
            return Err(Exception::range_error("An interleaved format has only one plane"));
        }
        // 4. Otherwise, if destFormat describes a planar AudioSampleFormat and if options.planeIndex is greater or
        //    equal to [[number of channels]], throw a RangeError.
        if destination_format.is_planar() && options.plane_index >= state.number_of_channels {
            return Err(Exception::range_error("The plane index is not that of a channel"));
        }
        // 5. If [[format]] does not equal destFormat and the User Agent does not support the requested
        //    AudioSampleFormat conversion, throw a NotSupportedError DOMException.
        // NB: Every conversion is supported.
        // 6. Let frameCount be the number of frames in the plane identified by options.planeIndex.
        let frame_count = state.number_of_frames;
        // 7. If options.frameOffset is greater than or equal to frameCount, throw a RangeError.
        if options.frame_offset >= frame_count {
            return Err(Exception::range_error("The frame offset is past the last frame"));
        }
        // 8. Let copyFrameCount be the difference of subtracting options.frameOffset from frameCount.
        let mut copy_frame_count = frame_count - options.frame_offset;
        // 9. If options.frameCount exists:
        if let Some(requested_frame_count) = options.frame_count {
            // 1. If options.frameCount is greater than copyFrameCount, throw a RangeError.
            if requested_frame_count > copy_frame_count {
                return Err(Exception::range_error("The frame count reaches past the last frame"));
            }
            // 2. Otherwise, assign options.frameCount to copyFrameCount.
            copy_frame_count = requested_frame_count;
        }
        // 10. Let elementCount be copyFrameCount.
        let mut element_count = copy_frame_count as usize;
        // 11. If destFormat describes an interleaved AudioSampleFormat, multiply elementCount by
        //     [[number of channels]]
        if !destination_format.is_planar() {
            element_count *= state.number_of_channels as usize;
        }
        // 12. return elementCount.
        Ok((element_count, destination_format))
    }

    // https://w3c.github.io/webcodecs/#dom-audiodata-allocationsize
    pub(crate) fn allocation_size(&self, _: &mut CallContext, options: AudioDataCopyToOptions) -> WebIdlResult<u32> {
        // 1. If [[Detached]] is true, throw an InvalidStateError DOMException.
        let state = self.open_state()?;
        // 2. Let copyElementCount be the result of running the Compute Copy Element Count algorithm with options.
        // 3.-4. Let destFormat be options.format, or [[format]].
        let (element_count, destination_format) = Self::compute_copy_element_count(&state, &options)?;
        // 5. Let bytesPerSample be the number of bytes per sample, as defined by the destFormat.
        // 6. Return the product of multiplying bytesPerSample by copyElementCount.
        u32::try_from(element_count * destination_format.bytes_per_sample())
            .map_err(|_| Exception::range_error("The AudioData is too large"))
    }

    // https://w3c.github.io/webcodecs/#dom-audiodata-copyto
    pub(crate) fn copy_to(
        &self,
        _: &mut CallContext,
        destination: AllowSharedBufferSource,
        options: AudioDataCopyToOptions,
    ) -> WebIdlResult<()> {
        // 1. If [[Detached]] is true, throw an InvalidStateError DOMException.
        let state = self.open_state()?;
        // 2. Let copyElementCount be the result of running the Compute Copy Element Count algorithm with options.
        // 3.-5. Let destFormat be options.format, or [[format]], and bytesPerSample its bytes per sample.
        let (element_count, destination_format) = Self::compute_copy_element_count(&state, &options)?;
        let byte_count = element_count * destination_format.bytes_per_sample();
        // 6. If the product of multiplying bytesPerSample by copyElementCount is greater than
        //    destination.byteLength, throw a RangeError.
        let destination = BufferSource::from(destination);
        let extent = destination.extent();
        let destination_length = if extent.buffer.is_detached() || extent.is_out_of_bounds {
            0
        } else {
            extent.byte_length
        };
        if byte_count > destination_length {
            return Err(Exception::range_error("The destination is smaller than the samples"));
        }

        // 7. Let resource be the media resource referenced by [[resource reference]].
        let resource = state.resource.as_ref().expect("an open AudioData has a resource");
        let source_format = state.format.expect("an open AudioData has a format");
        let channels = state.number_of_channels as usize;
        let frames = state.number_of_frames as usize;
        let source_bytes = source_format.bytes_per_sample();
        // The byte offset of the sample of the channel in the frame.
        let sample_offset = |channel: usize, frame: usize| {
            if source_format.is_planar() {
                (channel * frames + frame) * source_bytes
            } else {
                (frame * channels + channel) * source_bytes
            }
        };

        // 8. Let planeFrames be the region of resource corresponding to options.planeIndex.
        // 9. Copy elements of planeFrames into destination, starting with the frame positioned at options.frameOffset
        //    and stopping after copyElementCount samples have been copied. If destFormat does not equal [[format]],
        //    convert elements to the destFormat AudioSampleFormat while making the copy.
        let frame_offset = options.frame_offset as usize;
        let mut bytes = Vec::with_capacity(byte_count);
        for element in 0..element_count {
            let (channel, frame) = if destination_format.is_planar() {
                (options.plane_index as usize, frame_offset + element)
            } else {
                (element % channels, frame_offset + element / channels)
            };
            let offset = sample_offset(channel, frame);
            if same_sample_type(source_format, destination_format) {
                // The same type of sample is copied as it is.
                bytes.extend_from_slice(&resource[offset..offset + source_bytes]);
            } else {
                destination_format.write(source_format.read(resource, offset), &mut bytes);
            }
        }
        // SAFETY: The destination is attached and holds at least byte_count bytes from its byte offset; nothing runs
        //         script or allocates meanwhile.
        unsafe {
            let target = extent.buffer.with_data_block(|data_block| data_block.data_at(extent.byte_offset));
            core::ptr::copy_nonoverlapping(bytes.as_ptr(), target, bytes.len());
        }
        Ok(())
    }

    // https://w3c.github.io/webcodecs/#dom-audiodata-clone
    pub(crate) fn clone(&self, cx: &mut CallContext) -> WebIdlResult<Ref<AudioData>> {
        // 1. If [[Detached]] is true, throw an InvalidStateError DOMException.
        let state = self.open_state()?;
        // 2. Return the result of running the Clone AudioData algorithm with this.
        Ok(allocate(cx.vm(), |_| Self::from_state(state)))
    }

    // https://w3c.github.io/webcodecs/#dom-audiodata-close
    pub(crate) fn close(&self, _: &mut CallContext) -> WebIdlResult<()> {
        self.close_data();
        Ok(())
    }

    /// https://w3c.github.io/webcodecs/#close-audiodata
    fn close_data(&self) {
        let mut state = self.state.borrow_mut();
        // 1. Assign true to data's [[Detached]] internal slot.
        self.detached.set(true);
        // 2. Assign null to data's [[resource reference]].
        state.resource = None;
        // 3. Assign 0 to data's [[sample rate]].
        state.sample_rate = 0.0;
        // 4. Assign 0 to data's [[number of frames]].
        state.number_of_frames = 0;
        // 5. Assign 0 to data's [[number of channels]].
        state.number_of_channels = 0;
        // 6. Assign null to data's [[format]].
        state.format = None;
    }
}

/// Whether the two formats store the same type of sample, planar or interleaved.
fn same_sample_type(first: AudioSampleFormat, second: AudioSampleFormat) -> bool {
    use AudioSampleFormat::*;
    let kind = |format| match format {
        U8 | U8Planar => 0,
        S16 | S16Planar => 1,
        S32 | S32Planar => 2,
        F32 | F32Planar => 3,
    };
    kind(first) == kind(second)
}

const SAMPLE_FORMATS: [AudioSampleFormat; 8] = [
    AudioSampleFormat::U8,
    AudioSampleFormat::S16,
    AudioSampleFormat::S32,
    AudioSampleFormat::F32,
    AudioSampleFormat::U8Planar,
    AudioSampleFormat::S16Planar,
    AudioSampleFormat::S32Planar,
    AudioSampleFormat::F32Planar,
];


impl AudioState {
    /// The internal slots of an open AudioData and its samples, as it is serialized or transferred.
    fn encode(&self) -> Vec<u8> {
        let format = self.format.expect("an open AudioData has a format");
        let mut writer = ByteWriter::default();
        writer.u8(SAMPLE_FORMATS.iter().position(|member| *member == format).unwrap_or(0) as u8);
        writer.f32(self.sample_rate);
        writer.u32(self.number_of_frames);
        writer.u32(self.number_of_channels);
        writer.i64(self.timestamp);
        writer.bytes(self.resource.as_deref().expect("an open AudioData has a resource"));
        writer.bytes
    }

    /// The internal slots that encode() gave the bytes for, or None for bytes that do not describe an AudioData.
    fn decode(bytes: &[u8]) -> Option<Self> {
        let mut reader = ByteReader::new(bytes);
        let format = *SAMPLE_FORMATS.get(usize::from(reader.u8()?))?;
        let sample_rate = reader.f32()?;
        let number_of_frames = reader.u32()?;
        let number_of_channels = reader.u32()?;
        let timestamp = reader.i64()?;
        let samples = reader.bytes()?;
        // The samples are those of every channel in every frame, which copyTo() reads.
        let size = number_of_frames as usize * number_of_channels as usize * format.bytes_per_sample();
        if !(sample_rate > 0.0) || samples.len() != size {
            return None;
        }
        Some(Self {
            resource: Some(Rc::from(samples)),
            format: Some(format),
            sample_rate,
            number_of_frames,
            number_of_channels,
            timestamp,
        })
    }
}

impl Serializable for AudioData {
    /// https://w3c.github.io/webcodecs/#audiodata-transfer-serialization
    fn serialization_steps(
        &self,
        _: &mut CallContext,
        serialized: &mut SerializationWriter,
        for_storage: bool,
    ) -> WebIdlResult<()> {
        // 1. If value's [[Detached]] is true, throw a DataCloneError DOMException.
        if self.state.borrow().resource.is_none() {
            return Err(data_clone_error("A closed AudioData cannot be serialized"));
        }
        // 2. If forStorage is true, throw a DataCloneError.
        if for_storage {
            return Err(data_clone_error("An AudioData cannot be stored"));
        }
        // 3.-6. Assign a new reference to the resource and the remaining internal slots of value to serialized.
        // NB: The samples are copied, since the serialized AudioData may be read in another process.
        serialized.write_bytes(&self.state.borrow().encode());
        Ok(())
    }

    /// https://w3c.github.io/webcodecs/#audiodata-transfer-serialization
    fn deserialization_steps(_: &mut CallContext, serialized: &mut SerializationReader) -> WebIdlResult<Self> {
        let bytes = serialized.read_bytes()?;
        let state = AudioState::decode(&bytes).ok_or_else(|| data_clone_error("The AudioData cannot be read"))?;
        Ok(Self::from_state(state))
    }
}

impl Transferable for AudioData {
    fn detached(&self) -> &Cell<bool> {
        &self.detached
    }

    /// https://w3c.github.io/webcodecs/#audiodata-transfer-serialization
    fn transfer_steps(this: &Ref<Self>, _: &mut CallContext, data_holder: &mut TransferDataWriter) -> WebIdlResult<()> {
        // 1. If value's [[Detached]] is true, throw a DataCloneError DOMException.
        if this.state.borrow().resource.is_none() {
            return Err(data_clone_error("A closed AudioData cannot be transferred"));
        }
        // 2. For all AudioData internal slots in value, assign the value of each internal slot to a field in
        //    dataHolder with the same name as the internal slot.
        data_holder.write(&*this.state.borrow().encode());
        // 3. Run the Close AudioData algorithm with value.
        this.close_data();
        Ok(())
    }

    /// https://w3c.github.io/webcodecs/#audiodata-transfer-serialization
    fn transfer_receiving_steps(cx: &mut CallContext, data_holder: &mut TransferDataReader) -> WebIdlResult<Ref<Self>> {
        // 1. For all named fields in dataHolder, assign the value of each named field to the AudioData internal slot
        //    in value with the same name as the named field.
        let bytes = data_holder.read_bytes()?;
        let state = AudioState::decode(bytes).ok_or_else(|| data_clone_error("The AudioData cannot be read"))?;
        Ok(allocate(cx.vm(), |_| Self::from_state(state)))
    }
}
