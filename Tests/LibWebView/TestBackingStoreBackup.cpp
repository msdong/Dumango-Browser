/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibGfx/SharedImage.h>
#include <LibGfx/SharedImageBuffer.h>
#include <LibTest/TestCase.h>
#include <LibWebView/PageBackingStores.h>

static Vector<Gfx::SharedImage> two_images()
{
    static Vector<Gfx::SharedImageBuffer> s_buffers;
    Vector<Gfx::SharedImage> images;
    for (size_t i = 0; i < 2; ++i) {
        s_buffers.append(Gfx::SharedImageBuffer::create({ 4, 4 }));
        images.append(s_buffers.last().export_shared_image());
    }
    return images;
}

// A view of another process's page keeps the frame of the page before it, and gets rid of the backing stores of that page
// with a later message. It may have to paint at any time in between.
TEST_CASE(the_frame_kept_as_a_backup_is_on_display_until_a_new_one_arrives)
{
    WebView::PageBackingStores backing_stores;
    TRY_OR_FAIL(backing_stores.install({ 1, 2 }, two_images()));
    EXPECT(backing_stores.present(2, { 4, 4 }, 1).did_swap);

    auto expect_kept_frame = [&] {
        auto frame = backing_stores.displayed_frame();
        VERIFY(frame.has_value());
        EXPECT(frame->shared_image_buffer != nullptr);
        EXPECT_EQ(frame->size, Gfx::IntSize(4, 4));
        EXPECT(!frame->bitmap_id.has_value());
    };

    backing_stores.keep_front_as_backup();
    expect_kept_frame();

    // Keeping it once more must not lose it.
    backing_stores.keep_front_as_backup();
    expect_kept_frame();

    backing_stores.clear();
    expect_kept_frame();

    TRY_OR_FAIL(backing_stores.install({ 1, 2 }, two_images()));
    expect_kept_frame();

    EXPECT(backing_stores.present(2, { 4, 4 }, 1).did_swap);
    EXPECT_EQ(backing_stores.displayed_frame()->bitmap_id, 2);
}
