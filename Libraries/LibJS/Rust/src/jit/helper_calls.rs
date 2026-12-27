/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! The runtime helpers of the builtins JIT code calls without a native frame (`libjs_jit::snapshot::HelperCall`).
//! Each takes the VM, the `this` value and the arguments of the kinds its `HelperCall` lists (strings as values, int32
//! values as `i32`), runs no code, and returns what its `HelperResult` says, in 64 bits: the empty value where it
//! declines, having done nothing observable.

use libjs_jit::snapshot::Intrinsic;
use libjs_runtime_macros::{jit_abi, jit_function_address};

use crate::interpreter::vm::Vm;
use crate::layout::value::Value;
use crate::runtime::abstract_operations::can_be_held_weakly;
use crate::runtime::keyed_collections::canonicalize_keyed_collection_key;
use crate::runtime::map::Map;
use crate::runtime::regexp_prototype::regexp_builtin_exec_running_no_code;
use crate::runtime::set::Set;
use crate::runtime::string_prototype::{StringPrototype, trim_primitive_string};
use crate::runtime::weak_map::WeakMap;
use crate::utf16::TrimMode;

/// The address of the runtime helper of `intrinsic`, or 0 if JIT code calls it in another way. Every intrinsic with a
/// `HelperCall` has a helper here.
pub fn address(intrinsic: Intrinsic) -> u64 {
    match intrinsic {
        Intrinsic::StringPrototypeIndexOf => jit_function_address!(string_index_of),
        Intrinsic::StringPrototypeLastIndexOf => jit_function_address!(string_last_index_of),
        Intrinsic::StringPrototypeIncludes => jit_function_address!(string_includes),
        Intrinsic::StringPrototypeStartsWith => jit_function_address!(string_starts_with),
        Intrinsic::StringPrototypeEndsWith => jit_function_address!(string_ends_with),
        Intrinsic::StringPrototypeSlice => jit_function_address!(string_slice),
        Intrinsic::StringPrototypeSubstring => jit_function_address!(string_substring),
        Intrinsic::StringPrototypeToLowerCase => jit_function_address!(string_to_lowercase),
        Intrinsic::StringPrototypeToUpperCase => jit_function_address!(string_to_uppercase),
        Intrinsic::StringPrototypeTrim => jit_function_address!(string_trim),
        Intrinsic::StringPrototypeTrimStart => jit_function_address!(string_trim_start),
        Intrinsic::StringPrototypeTrimEnd => jit_function_address!(string_trim_end),
        Intrinsic::RegExpPrototypeExec => jit_function_address!(regexp_exec),
        Intrinsic::MapPrototypeGet => jit_function_address!(map_get),
        Intrinsic::MapPrototypeHas => jit_function_address!(map_has),
        Intrinsic::MapPrototypeSet => jit_function_address!(map_set),
        Intrinsic::SetPrototypeHas => jit_function_address!(set_has),
        Intrinsic::SetPrototypeAdd => jit_function_address!(set_add),
        Intrinsic::WeakMapPrototypeGet => jit_function_address!(weak_map_get),
        Intrinsic::WeakMapPrototypeHas => jit_function_address!(weak_map_has),
        Intrinsic::DataViewPrototypeGet(element) => super::data_view_helpers::getter_address(element),
        Intrinsic::DataViewPrototypeSet(element) => super::data_view_helpers::setter_address(element),
        Intrinsic::FunctionPrototypeApply
        | Intrinsic::FunctionPrototypeCall
        | Intrinsic::ArrayPrototypePush
        | Intrinsic::ArrayPrototypeSlice
        | Intrinsic::ArrayPrototypeSplice
        | Intrinsic::ObjectPrototypeHasOwnProperty
        | Intrinsic::StringFromCharCode
        | Intrinsic::StringConstructor
        | Intrinsic::ArrayConstructor
        | Intrinsic::ObjectConstructor
        | Intrinsic::BooleanConstructor
        | Intrinsic::TypedArrayPrototypeLength
        | Intrinsic::MathMax
        | Intrinsic::MathMin
        | Intrinsic::MathImul => 0,
    }
}

/// The string of a value JIT code checked to be a string.
fn string(value: u64) -> Value {
    let value = Value::from_bits(value);
    assert!(value.is_string());
    value
}

/// An int32 result, zero-extended.
fn int32(value: Value) -> u64 {
    // NB: Strings are shorter than 2^31 code units, so their indices are int32 values.
    u64::from(value.as_i32() as u32)
}

/// `string.indexOf(search_string, position)`.
#[jit_abi]
extern "C" fn string_index_of(_vm: &Vm, string_value: u64, search_string: u64, position: i32) -> u64 {
    let (string_value, search_string) = (string(string_value), string(search_string));
    int32(StringPrototype::index_of_string(
        string_value.as_string(),
        search_string.as_string(),
        f64::from(position),
    ))
}

/// `string.toLowerCase()`.
#[jit_abi]
extern "C" fn string_to_lowercase(vm: &Vm, string_value: u64) -> u64 {
    StringPrototype::to_lowercase_string(vm, string(string_value).as_string()).0
}

/// `string.toUpperCase()`.
#[jit_abi]
extern "C" fn string_to_uppercase(vm: &Vm, string_value: u64) -> u64 {
    StringPrototype::to_uppercase_string(vm, string(string_value).as_string()).0
}

/// `string.lastIndexOf(search_string, position)`.
#[jit_abi]
extern "C" fn string_last_index_of(_vm: &Vm, string_value: u64, search_string: u64, position: i32) -> u64 {
    let (string_value, search_string) = (string(string_value), string(search_string));
    int32(StringPrototype::last_index_of_string(
        string_value.as_string(),
        search_string.as_string(),
        f64::from(position),
    ))
}

/// `string.includes(search_string, position)`.
#[jit_abi]
extern "C" fn string_includes(_vm: &Vm, string_value: u64, search_string: u64, position: i32) -> u64 {
    let (string_value, search_string) = (string(string_value), string(search_string));
    u64::from(StringPrototype::includes_string(
        string_value.as_string(),
        search_string.as_string(),
        f64::from(position),
    ))
}

/// `string.startsWith(search_string, position)`.
#[jit_abi]
extern "C" fn string_starts_with(_vm: &Vm, string_value: u64, search_string: u64, position: i32) -> u64 {
    let (string_value, search_string) = (string(string_value), string(search_string));
    u64::from(StringPrototype::starts_with_string(
        string_value.as_string(),
        search_string.as_string(),
        f64::from(position),
    ))
}

/// `string.endsWith(search_string, end_position)`.
#[jit_abi]
extern "C" fn string_ends_with(_vm: &Vm, string_value: u64, search_string: u64, end_position: i32) -> u64 {
    let (string_value, search_string) = (string(string_value), string(search_string));
    u64::from(StringPrototype::ends_with_string(
        string_value.as_string(),
        search_string.as_string(),
        f64::from(end_position),
    ))
}

/// `string.slice(start, end)`.
#[jit_abi]
extern "C" fn string_slice(vm: &Vm, string_value: u64, start: i32, end: i32) -> u64 {
    StringPrototype::slice_string(vm, string(string_value).as_string(), f64::from(start), f64::from(end)).0
}

/// `string.substring(start, end)`.
#[jit_abi]
extern "C" fn string_substring(vm: &Vm, string_value: u64, start: i32, end: i32) -> u64 {
    StringPrototype::substring_string(vm, string(string_value).as_string(), f64::from(start), f64::from(end)).0
}

/// `string.trim()`.
#[jit_abi]
extern "C" fn string_trim(vm: &Vm, string_value: u64) -> u64 {
    trim_primitive_string(vm, string(string_value).as_string(), TrimMode::Both).0
}

/// `string.trimStart()`.
#[jit_abi]
extern "C" fn string_trim_start(vm: &Vm, string_value: u64) -> u64 {
    trim_primitive_string(vm, string(string_value).as_string(), TrimMode::Left).0
}

/// `string.trimEnd()`.
#[jit_abi]
extern "C" fn string_trim_end(vm: &Vm, string_value: u64) -> u64 {
    trim_primitive_string(vm, string(string_value).as_string(), TrimMode::Right).0
}

/// `regexp.exec(string)`, for a RegExp object `regexp` whose exec runs no code (see
/// `regexp_builtin_exec_running_no_code()`).
#[jit_abi]
extern "C" fn regexp_exec(vm: &Vm, regexp: u64, string_value: u64) -> u64 {
    regexp_builtin_exec_running_no_code(vm, Value::from_bits(regexp), string(string_value).as_string())
        .map_or(Value::EMPTY.0, |result| result.0)
}

/// The object of a class a `this` value is, if it is one.
macro_rules! receiver {
    ($value:expr, $class:ty) => {{
        let value = Value::from_bits($value);
        value
            .is_object()
            .then(|| value.as_object().downcast::<$class>())
            .flatten()
    }};
}

/// `map.get(key)`, or the empty value if the `this` value is no Map.
#[jit_abi]
extern "C" fn map_get(_vm: &Vm, map_value: u64, key: u64) -> u64 {
    let Some(map) = receiver!(map_value, Map) else {
        return Value::EMPTY.0;
    };
    map.map_get(canonicalize_keyed_collection_key(Value::from_bits(key)))
        .unwrap_or(Value::UNDEFINED)
        .0
}

/// `map.has(key)`, or the empty value if the `this` value is no Map.
#[jit_abi]
extern "C" fn map_has(_vm: &Vm, map_value: u64, key: u64) -> u64 {
    let Some(map) = receiver!(map_value, Map) else {
        return Value::EMPTY.0;
    };
    Value::from_bool(map.map_has(canonicalize_keyed_collection_key(Value::from_bits(key)))).0
}

/// `map.set(key, value)`, or the empty value if the `this` value is no Map.
#[jit_abi]
extern "C" fn map_set(vm: &Vm, map_value: u64, key: u64, value: u64) -> u64 {
    let Some(map) = receiver!(map_value, Map) else {
        return Value::EMPTY.0;
    };
    let key = canonicalize_keyed_collection_key(Value::from_bits(key));
    map.map_set(vm, key, Value::from_bits(value));
    map_value
}

/// `set.has(value)`, or the empty value if the `this` value is no Set.
#[jit_abi]
extern "C" fn set_has(_vm: &Vm, set_value: u64, value: u64) -> u64 {
    let Some(set) = receiver!(set_value, Set) else {
        return Value::EMPTY.0;
    };
    Value::from_bool(set.set_has(canonicalize_keyed_collection_key(Value::from_bits(value)))).0
}

/// `set.add(value)`, or the empty value if the `this` value is no Set.
#[jit_abi]
extern "C" fn set_add(vm: &Vm, set_value: u64, value: u64) -> u64 {
    let Some(set) = receiver!(set_value, Set) else {
        return Value::EMPTY.0;
    };
    set.set_add(vm, canonicalize_keyed_collection_key(Value::from_bits(value)));
    set_value
}

/// `weak_map.get(key)`, or the empty value if the `this` value is no WeakMap.
#[jit_abi]
extern "C" fn weak_map_get(_vm: &Vm, weak_map_value: u64, key: u64) -> u64 {
    let Some(weak_map) = receiver!(weak_map_value, WeakMap) else {
        return Value::EMPTY.0;
    };
    let key = Value::from_bits(key);
    can_be_held_weakly(key)
        .then(|| weak_map.weak_map_get(key.as_cell()))
        .flatten()
        .unwrap_or(Value::UNDEFINED)
        .0
}

/// `weak_map.has(key)`, or the empty value if the `this` value is no WeakMap.
#[jit_abi]
extern "C" fn weak_map_has(_vm: &Vm, weak_map_value: u64, key: u64) -> u64 {
    let Some(weak_map) = receiver!(weak_map_value, WeakMap) else {
        return Value::EMPTY.0;
    };
    let key = Value::from_bits(key);
    Value::from_bool(can_be_held_weakly(key) && weak_map.weak_map_has(key.as_cell())).0
}
