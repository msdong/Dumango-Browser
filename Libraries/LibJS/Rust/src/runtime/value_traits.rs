/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! Hashing values the way Map and Set tell their keys apart.

use core::hash::{BuildHasher, Hash, Hasher};

use crate::layout::value::Value;
use crate::utf16::Utf16View;
use crate::runtime::value::same_value;

/// A value as a hash key: hashed by its contents and compared with SameValue.
#[derive(Clone, Copy)]
pub struct ValueTraitsKey(pub Value);

/// Hashes the code units of a string four at a time, as the little-endian word of four UTF-16 code units, so that equal
/// strings hash the same whether they are kept as Latin-1 or as UTF-16.
fn hash_code_units<H: Hasher>(view: Utf16View<'_>, state: &mut H) {
    match view {
        Utf16View::Ascii(units) | Utf16View::Latin1(units) => {
            state.write_usize(units.len());
            let mut chunks = units.chunks_exact(4);
            for chunk in &mut chunks {
                state.write_u64(
                    u64::from(chunk[0])
                        | u64::from(chunk[1]) << 16
                        | u64::from(chunk[2]) << 32
                        | u64::from(chunk[3]) << 48,
                );
            }
            let mut tail = 0u64;
            for (index, &unit) in chunks.remainder().iter().enumerate() {
                tail |= u64::from(unit) << (16 * index);
            }
            state.write_u64(tail);
        }
        Utf16View::Utf16(units) => {
            state.write_usize(units.len());
            let mut chunks = units.chunks_exact(4);
            for chunk in &mut chunks {
                state.write_u64(
                    u64::from(chunk[0])
                        | u64::from(chunk[1]) << 16
                        | u64::from(chunk[2]) << 32
                        | u64::from(chunk[3]) << 48,
                );
            }
            let mut tail = 0u64;
            for (index, &unit) in chunks.remainder().iter().enumerate() {
                tail |= u64::from(unit) << (16 * index);
            }
            state.write_u64(tail);
        }
    }
}

impl Hash for ValueTraitsKey {
    fn hash<H: Hasher>(&self, state: &mut H) {
        let mut value = self.0;
        assert!(!value.is_empty());
        if value.is_string() {
            hash_code_units(value.as_string().utf16_string_view(), state);
            return;
        }

        if value.is_bigint() {
            value.as_bigint().big_integer().hash(state);
            return;
        }

        // In the IEEE 754 standard a NaN value is encoded as any value from 0x7ff0000000000001 to 0x7fffffffffffffff,
        // with the least significant bits (referred to as the 'payload') carrying some kind of diagnostic information
        // indicating the source of the NaN. Since ECMA262 does not differentiate between different kinds of NaN values,
        // Sets and Maps must not differentiate between them either.
        // This is achieved by replacing any NaN value by a canonical qNaN.
        if value.is_nan() {
            value = Value::from_f64(f64::NAN);
        }

        // NB: A cell may move, so it is hashed by its identity, not its address.
        if value.is_cell() {
            value.as_cell().hash(state);
            return;
        }

        // FIXME: Is this the best way to hash doubles & ints?
        state.write_u64(value.0);
    }
}

impl PartialEq for ValueTraitsKey {
    fn eq(&self, other: &Self) -> bool {
        same_value(self.0, other.0)
    }
}

impl Eq for ValueTraitsKey {}

/// ValueTraits::hash(), for tables that keep their values elsewhere and only hold the hashes.
pub fn value_traits_hash(value: Value) -> u64 {
    foldhash::fast::FixedState::default().hash_one(ValueTraitsKey(value))
}
