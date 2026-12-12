/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Array.h>
#include <AK/NeverDestroyed.h>
#include <LibWeb/DOM/Element.h>
#include <LibWeb/DOM/SplitClassAttribute.h>
#include <LibWebCommon/Infra/CharacterTypes.h>

namespace Web::DOM {

static constexpr size_t split_class_attribute_cache_size = 64;

SplitClassAttribute const& split_class_attribute(Utf16View value)
{
    static NeverDestroyed<Array<SplitClassAttribute, split_class_attribute_cache_size>> cache;
    auto& entry = (*cache)[value.hash() % split_class_attribute_cache_size];
    if (!entry.classes.is_empty() && entry.value.utf16_view() == value)
        return entry;

    entry.value = Utf16String::from_utf16(value);
    entry.classes.clear_with_capacity();
    entry.name_filter_bits = 0;

    // https://infra.spec.whatwg.org/#split-on-ascii-whitespace
    size_t start = 0;
    for (size_t i = 0; i <= value.length_in_code_units(); ++i) {
        if (i != value.length_in_code_units() && !Infra::is_ascii_whitespace(value.code_unit_at(i)))
            continue;
        if (i > start) {
            entry.classes.append(Utf16FlyString::from_utf16(value.substring_view(start, i - start)));
            entry.name_filter_bits |= Element::name_filter_bit(entry.classes.last());
        }
        start = i + 1;
    }
    return entry;
}

}
