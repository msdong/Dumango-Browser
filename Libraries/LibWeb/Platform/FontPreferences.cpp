/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Atomic.h>
#include <LibWeb/Platform/FontPreferences.h>

namespace Web::Platform {

static Atomic<int, AK::MemoryOrder::memory_order_relaxed> s_default_font_size { 16 };
static Atomic<int, AK::MemoryOrder::memory_order_relaxed> s_default_monospace_font_size { 13 };

CSSPixels default_font_size()
{
    return s_default_font_size.load();
}

CSSPixels default_monospace_font_size()
{
    return s_default_monospace_font_size.load();
}

void set_font_sizes(int default_font_size, int default_monospace_font_size)
{
    s_default_font_size.store(FontPreferences::clamped_size(default_font_size));
    s_default_monospace_font_size.store(FontPreferences::clamped_size(default_monospace_font_size));
}

}
