/*
 * Copyright (c) 2026-present, the Dumango developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! One CRLite filter, queried where it lies in the mapped file. Only where each issuer's entry starts is kept in memory,
//! four bytes for each of about a thousand issuers; all else stays in the file, which every process shares.

use crate::reader::{Encoding, Reader, word_at};

const COVERAGE_ENTRY_SIZE: usize = 48;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Membership {
    Revoked,
    Good,
    NotEnrolled,
    NotCovered,
}

struct Block {
    issuer: [u8; 32],
    approx_m: usize,
    approx_rank: usize,
    approx_offset: usize,
    exact_m: usize,
    exact_offset: usize,
    inverted: bool,
    exception_count: usize,
    exceptions_at: usize,
}

#[derive(Clone, Copy)]
struct Words {
    offset: usize,
    count: usize,
}

pub struct Filter<'a> {
    data: &'a [u8],
    encoding: Encoding,
    coverage_at: usize,
    coverage_count: usize,
    // NB: Entries are sorted by issuer, as Mozilla writes them from a sorted map; parse() makes sure of it.
    blocks: Vec<u32>,
    columns: Vec<Words>,
    exact: Words,
}

fn read_words(reader: &mut Reader) -> Option<Words> {
    let count = reader.size(4)?;
    let offset = reader.position();
    reader.skip(count.checked_mul(8)?)?;
    Some(Words { offset, count })
}

fn read_block(reader: &mut Reader) -> Option<Block> {
    let issuer = match reader.encoding() {
        Encoding::V3 => {
            if reader.size(8)? != 32 {
                return None;
            }
            reader.array32()?
        }
        Encoding::V4 => reader.array32()?,
    };
    let (approx_m, approx_rank, approx_offset, exact_m, exact_offset) = match reader.encoding() {
        Encoding::V3 => {
            let approx_m = reader.size(8)?;
            let exact_m = reader.size(8)?;
            (approx_m, reader.size(8)?, reader.size(8)?, exact_m, reader.size(8)?)
        }
        Encoding::V4 => (reader.size(4)?, reader.size(1)?, reader.size(4)?, reader.size(4)?, reader.size(4)?),
    };
    let inverted = reader.u8()? != 0;
    let exception_count = reader.size(2)?;
    let exceptions_at = reader.position();
    for _ in 0..exception_count {
        let length = reader.size(1)?;
        reader.skip(length)?;
    }
    Some(Block { issuer, approx_m, approx_rank, approx_offset, exact_m, exact_offset, inverted, exception_count, exceptions_at })
}

impl<'a> Filter<'a> {
    pub fn parse(data: &'a [u8]) -> Option<Self> {
        let mut reader = Reader::new(data)?;
        let encoding = reader.encoding();
        let coverage_count = reader.size(2)?;
        let coverage_at = reader.position();
        reader.skip(coverage_count.checked_mul(COVERAGE_ENTRY_SIZE)?)?;
        let block_count = reader.size(4)?;
        let mut blocks = Vec::with_capacity(block_count.min(1 << 16));
        let mut previous: Option<[u8; 32]> = None;
        for _ in 0..block_count {
            blocks.push(u32::try_from(reader.position()).ok()?);
            let block = read_block(&mut reader)?;
            if previous.is_some_and(|previous| previous >= block.issuer) {
                return None;
            }
            previous = Some(block.issuer);
        }
        let column_count = reader.size(1)?;
        let mut columns = Vec::with_capacity(column_count.min(256));
        for _ in 0..column_count {
            columns.push(read_words(&mut reader)?);
        }
        let exact = read_words(&mut reader)?;
        let filter = Self { data, encoding, coverage_at, coverage_count, blocks, columns, exact };
        if !reader.is_at_end() || filter.blocks.iter().any(|offset| filter.block_at(*offset).is_none_or(|block| block.approx_rank > filter.columns.len())) {
            return None;
        }
        Some(filter)
    }

    fn reader_at(&self, position: usize) -> Option<Reader<'a>> {
        Some(Reader::new(self.data)?.at(position))
    }

    fn block_at(&self, offset: u32) -> Option<Block> {
        read_block(&mut self.reader_at(offset as usize)?)
    }

    pub fn covers(&self, log_id: &[u8; 32], timestamp: u64) -> bool {
        let Some(mut reader) = self.reader_at(self.coverage_at) else {
            return false;
        };
        for _ in 0..self.coverage_count {
            let (Some(id), Some(low), Some(high)) = (reader.array32(), reader.u64(), reader.u64()) else {
                return false;
            };
            if id == *log_id && low <= timestamp && timestamp <= high {
                return true;
            }
        }
        false
    }

    /// The state of a certificate, whose issuer key hash and `issuer_serial_hash` (SHA-256 of the issuer key hash and
    /// the serial) are given, by the first timestamp of a log this filter covers.
    pub fn query(&self, issuer: &[u8; 32], serial: &[u8], issuer_serial_hash: &[u8; 32], timestamps: &[([u8; 32], u64)]) -> Membership {
        if !timestamps.iter().any(|(log_id, timestamp)| self.covers(log_id, *timestamp)) {
            return Membership::NotCovered;
        }
        let found = self.blocks.binary_search_by(|offset| self.block_at(*offset).map_or(std::cmp::Ordering::Less, |block| block.issuer.cmp(issuer)));
        let Some(block) = found.ok().and_then(|index| self.block_at(self.blocks[index])) else {
            return Membership::NotEnrolled;
        };
        if self.is_member(&block, serial, issuer_serial_hash) {
            Membership::Revoked
        } else {
            Membership::Good
        }
    }

    fn is_member(&self, block: &Block, serial: &[u8], issuer_serial_hash: &[u8; 32]) -> bool {
        let found = (|| {
            if block.approx_m == 0 {
                return false;
            }
            let approx = Equation::new(issuer_serial_hash, block.approx_m, block.approx_offset);
            if self.columns[..block.approx_rank].iter().any(|column| self.evaluate(&approx, *column) != 0) {
                return false;
            }
            let exact = Equation::new(issuer_serial_hash, block.exact_m, block.exact_offset);
            if self.evaluate(&exact, self.exact) != 0 {
                return false;
            }
            !self.is_exception(block, serial)
        })();
        found != block.inverted
    }

    fn is_exception(&self, block: &Block, serial: &[u8]) -> bool {
        let Some(mut reader) = self.reader_at(block.exceptions_at) else {
            return false;
        };
        for _ in 0..block.exception_count {
            let Some(exception) = reader.size(1).and_then(|length| reader.bytes(length)) else {
                return false;
            };
            if exception == serial {
                return true;
            }
        }
        false
    }

    /// The parity of the equation's row against the words, as in the ribbon filters of the clubcard construction.
    fn evaluate(&self, equation: &Equation, words: Words) -> u32 {
        let limb = equation.start / 64;
        let shift = equation.start % 64;
        let mut result = 0u64;
        for i in limb..words.count.min(limb.saturating_add(4)) {
            let mut word = word_at(self.data, self.encoding, words.offset, i) >> shift;
            if i + 1 < words.count && shift != 0 {
                word |= word_at(self.data, self.encoding, words.offset, i + 1) << (64 - shift);
            }
            result ^= word & equation.coefficients[i - limb];
        }
        result.count_ones() & 1
    }
}

struct Equation {
    start: usize,
    coefficients: [u64; 4],
}

impl Equation {
    fn new(issuer_serial_hash: &[u8; 32], m: usize, offset: usize) -> Self {
        let mut coefficients = [0u64; 4];
        for (coefficient, chunk) in coefficients.iter_mut().zip(issuer_serial_hash.as_chunks::<8>().0) {
            *coefficient = u64::from_le_bytes(*chunk);
        }
        coefficients[0] |= 1;
        let row = usize::try_from(coefficients[3] % (m.max(1) as u64)).unwrap_or(0);
        Self { start: row.saturating_add(offset), coefficients }
    }
}
