/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Utf16FlyString.h>
#include <AK/Utf16String.h>
#include <AK/Vector.h>

namespace Web::DOM {

// The classes of a class attribute value, split on ASCII whitespace, with the bits they set in an element's name filter.
struct SplitClassAttribute {
    Utf16String value;
    Vector<Utf16FlyString, 1> classes;
    u64 name_filter_bits { 0 };
};

// OPTIMIZATION: A page gives many elements the same class attribute, so the values split most recently are kept in a
//               small table indexed by their hash. The entry returned is valid until the next call.
SplitClassAttribute const& split_class_attribute(Utf16View value);

}
