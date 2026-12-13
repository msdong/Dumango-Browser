/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/Function.h>
#include <AK/HashMap.h>
#include <AK/Noncopyable.h>
#include <AK/NonnullOwnPtr.h>
#include <AK/Time.h>
#include <core/SkPath.h>

namespace Compositor {

// The shapes that box shadows of boxes other than rounded rectangles cast. Each one is worked out with path operations
// that cost milliseconds for a shape of many curves, and a box under a text field is drawn again with every key
// press, so the shapes are kept while the shadows are drawn. Keeping the same Skia path also lets Skia keep the blurred
// mask it makes from it.
class BoxShadowShapeCache {
    AK_MAKE_NONCOPYABLE(BoxShadowShapeCache);
    AK_MAKE_NONMOVABLE(BoxShadowShapeCache);
    AK_ALLOC_WITH_KMALLOC;

public:
    BoxShadowShapeCache();
    ~BoxShadowShapeCache();

    struct Shapes {
        // The box's own shape, which the shadow is clipped to or out of.
        SkPath shape;
        // The shape that casts the shadow.
        SkPath shadow_shape;
    };

    // The shapes for the inputs in key, which says all that compute() reads.
    Shapes const& shapes(ReadonlyBytes key, Function<Shapes()> const& compute);

private:
    struct Entry;

    void drop_shapes_not_drawn_lately(MonotonicTime now);

    HashMap<u32, NonnullOwnPtr<Entry>> m_entries;
    MonotonicTime m_last_sweep { MonotonicTime::now() };
};

}
