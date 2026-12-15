/*
 * Copyright (c) 2026-present, the Dumango developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Bounds-checked reading of a Mozilla CRLite filter file. Two encodings exist: version 3 is bincode (little-endian,
//! eight-byte lengths), version 4 is big-endian with lengths as short as they need to be.

#[derive(Clone, Copy, PartialEq, Eq)]
pub enum Encoding {
    V3,
    V4,
}

pub struct Reader<'a> {
    data: &'a [u8],
    position: usize,
    encoding: Encoding,
}

impl<'a> Reader<'a> {
    pub fn new(data: &'a [u8]) -> Option<Self> {
        let encoding = match data.get(..2)? {
            [3, 0] => Encoding::V3,
            [4, 0] => Encoding::V4,
            _ => return None,
        };
        Some(Self { data, position: 2, encoding })
    }

    /// A reader of the same file at another position.
    pub fn at(&self, position: usize) -> Self {
        Self { data: self.data, position, encoding: self.encoding }
    }

    pub fn encoding(&self) -> Encoding {
        self.encoding
    }

    pub fn position(&self) -> usize {
        self.position
    }

    pub fn is_at_end(&self) -> bool {
        self.position == self.data.len()
    }

    pub fn bytes(&mut self, count: usize) -> Option<&'a [u8]> {
        let end = self.position.checked_add(count)?;
        let bytes = self.data.get(self.position..end)?;
        self.position = end;
        Some(bytes)
    }

    pub fn skip(&mut self, count: usize) -> Option<()> {
        self.bytes(count).map(|_| ())
    }

    pub fn array32(&mut self) -> Option<[u8; 32]> {
        self.bytes(32)?.try_into().ok()
    }

    fn number(&mut self, size: usize) -> Option<u64> {
        let bytes = self.bytes(size)?;
        let mut value = 0u64;
        match self.encoding {
            Encoding::V3 => bytes.iter().rev().for_each(|byte| value = (value << 8) | u64::from(*byte)),
            Encoding::V4 => bytes.iter().for_each(|byte| value = (value << 8) | u64::from(*byte)),
        }
        Some(value)
    }

    pub fn u8(&mut self) -> Option<u8> {
        self.bytes(1).map(|bytes| bytes[0])
    }

    pub fn u64(&mut self) -> Option<u64> {
        self.number(8)
    }

    /// A size field: eight bytes in version 3, `v4_size` bytes in version 4.
    pub fn size(&mut self, v4_size: usize) -> Option<usize> {
        let size = match self.encoding {
            Encoding::V3 => 8,
            Encoding::V4 => v4_size,
        };
        usize::try_from(self.number(size)?).ok()
    }
}

/// Reads word `index` of a run of 64-bit words that starts at `offset`, in the file's byte order.
pub fn word_at(data: &[u8], encoding: Encoding, offset: usize, index: usize) -> u64 {
    let start = offset + index * 8;
    let bytes: [u8; 8] = data.get(start..start + 8).and_then(|bytes| bytes.try_into().ok()).unwrap_or([0; 8]);
    match encoding {
        Encoding::V3 => u64::from_le_bytes(bytes),
        Encoding::V4 => u64::from_be_bytes(bytes),
    }
}
