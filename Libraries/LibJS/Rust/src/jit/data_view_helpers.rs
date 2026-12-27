/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! The runtime helpers of the accessors of DataView.prototype (see `helper_calls`). They decline for everything but
//! numbers at places inside the view, so that the builtins convert and throw.

use libjs_jit::ir::TypedArrayElement;
use libjs_runtime_macros::{jit_abi, jit_function_address};

use crate::interpreter::vm::Vm;
use crate::layout::value::Value;
use crate::runtime::array_buffer::{DataBlock, ElementType, numeric_to_raw_bytes, raw_bytes_to_numeric};
use crate::runtime::data_view::DataView;

/// Calls `access` with the data block of the DataView `view` and the place in it of the `SIZE` bytes at `index`, if
/// `view` is a DataView that has them. The block of a detached buffer has no bytes.
#[inline(always)]
fn with_bytes_in_view<const SIZE: usize, R>(
    view: u64,
    index: i32,
    access: impl FnOnce(&DataBlock, usize) -> R,
) -> Option<R> {
    let view = Value::from_bits(view);
    if !view.is_object() {
        return None;
    }
    let view = view.as_object().downcast::<DataView>()?;
    let index = usize::try_from(index).ok()?;
    view.viewed_array_buffer().with_data_block(|block| {
        let block_size = block.size();
        let start = view.byte_offset();
        let length = view.byte_length();
        let end = if length.is_auto() {
            block_size
        } else {
            start.checked_add(length.length())?
        };
        let place = start.checked_add(index)?;
        (end <= block_size && place.checked_add(SIZE)? <= end).then(|| access(block, place))
    })
}

macro_rules! accessors {
    ($($element:ident, $size:literal, $getter:ident, $setter:ident;)*) => {
        $(
            #[jit_abi]
            extern "C" fn $getter(vm: &Vm, view: u64, index: i32, little_endian: u64) -> u64 {
                with_bytes_in_view::<$size, _>(view, index, |block, place| {
                    let mut bytes = [0u8; $size];
                    block.copy_to(place, &mut bytes);
                    let little_endian = $size == 1 || Value::from_bits(little_endian).to_boolean();
                    raw_bytes_to_numeric(vm, ElementType::$element, &mut bytes, little_endian)
                })
                .unwrap_or(Value::EMPTY)
                .0
            }

            #[jit_abi]
            extern "C" fn $setter(vm: &Vm, view: u64, index: i32, value: u64, little_endian: u64) -> u64 {
                let value = Value::from_bits(value);
                if !value.is_number() {
                    return Value::EMPTY.0;
                }
                with_bytes_in_view::<$size, _>(view, index, |block, place| {
                    let little_endian = $size == 1 || Value::from_bits(little_endian).to_boolean();
                    let bytes = numeric_to_raw_bytes(vm, ElementType::$element, value, little_endian);
                    block.overwrite(place, &bytes[..$size]);
                    Value::UNDEFINED
                })
                .unwrap_or(Value::EMPTY)
                .0
            }
        )*

        /// The address of the helper of the getter for elements of the type.
        pub fn getter_address(element: TypedArrayElement) -> u64 {
            match element {
                $(TypedArrayElement::$element => jit_function_address!($getter),)*
                TypedArrayElement::Uint8Clamped => unreachable!("DataView has no accessors for clamped bytes"),
            }
        }

        /// The address of the helper of the setter for elements of the type.
        pub fn setter_address(element: TypedArrayElement) -> u64 {
            match element {
                $(TypedArrayElement::$element => jit_function_address!($setter),)*
                TypedArrayElement::Uint8Clamped => unreachable!("DataView has no accessors for clamped bytes"),
            }
        }
    };
}

accessors! {
    Int8, 1, get_int_8, set_int_8;
    Uint8, 1, get_uint_8, set_uint_8;
    Int16, 2, get_int_16, set_int_16;
    Uint16, 2, get_uint_16, set_uint_16;
    Int32, 4, get_int_32, set_int_32;
    Uint32, 4, get_uint_32, set_uint_32;
    Float32, 4, get_float_32, set_float_32;
    Float64, 8, get_float_64, set_float_64;
}
