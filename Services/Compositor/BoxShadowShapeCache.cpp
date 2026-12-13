/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/StringHash.h>
#include <Compositor/BoxShadowShapeCache.h>

namespace Compositor {

// A shape not drawn for this long belongs to a box that is no longer on screen.
static constexpr auto shape_lifetime = AK::Duration::from_seconds(10);
static constexpr auto sweep_interval = AK::Duration::from_seconds(1);
// Shapes are small, but a page can cast many shadows. Past this many the cache starts again.
static constexpr size_t max_shapes = 512;

struct BoxShadowShapeCache::Entry {
    AK_ALLOC_WITH_KMALLOC;

    Entry(ByteBuffer key, Shapes shapes, MonotonicTime now)
        : key(move(key))
        , shapes(move(shapes))
        , last_used(now)
    {
    }

    ByteBuffer key;
    Shapes shapes;
    MonotonicTime last_used;
};

BoxShadowShapeCache::BoxShadowShapeCache() = default;
BoxShadowShapeCache::~BoxShadowShapeCache() = default;

BoxShadowShapeCache::Shapes const& BoxShadowShapeCache::shapes(ReadonlyBytes key, Function<Shapes()> const& compute)
{
    auto now = MonotonicTime::now_coarse();
    if (now - m_last_sweep >= sweep_interval)
        drop_shapes_not_drawn_lately(now);

    auto hash = string_hash(reinterpret_cast<char const*>(key.data()), key.size());
    if (auto it = m_entries.find(hash); it != m_entries.end() && it->value->key.bytes() == key) {
        it->value->last_used = now;
        return it->value->shapes;
    }

    if (m_entries.size() >= max_shapes)
        m_entries.clear();
    auto entry = make<Entry>(MUST(ByteBuffer::copy(key)), compute(), now);
    auto& shapes = entry->shapes;
    m_entries.set(hash, move(entry));
    return shapes;
}

void BoxShadowShapeCache::drop_shapes_not_drawn_lately(MonotonicTime now)
{
    m_last_sweep = now;
    m_entries.remove_all_matching([&](auto, auto const& entry) {
        return now - entry->last_used >= shape_lifetime;
    });
}

}
