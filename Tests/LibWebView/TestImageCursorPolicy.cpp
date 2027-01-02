/*
 * Copyright (c) 2027-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/NumericLimits.h>
#include <LibTest/TestCase.h>
#include <LibWebView/ImageCursorPolicy.h>

using WebView::image_cursor_hotspot_within;
using WebView::may_show_image_cursor;

static constexpr Gfx::IntSize view { 800, 600 };

TEST_CASE(ordinary_pointer_is_shown_everywhere)
{
    EXPECT(may_show_image_cursor({ 32, 32 }, { 0, 0 }, { 400, 300 }, view));
    EXPECT(may_show_image_cursor({ 32, 32 }, { 31, 31 }, { 0, 0 }, view));
    EXPECT(may_show_image_cursor({ 32, 32 }, { 0, 0 }, { 799, 599 }, view));
}

TEST_CASE(large_pointer_stays_within_the_page)
{
    EXPECT(may_show_image_cursor({ 128, 128 }, { 0, 0 }, { 400, 300 }, view));
    EXPECT(may_show_image_cursor({ 128, 128 }, { 64, 64 }, { 64, 64 }, view));
    EXPECT(may_show_image_cursor({ 128, 128 }, { 0, 0 }, { 672, 472 }, view));
    EXPECT(!may_show_image_cursor({ 128, 128 }, { 64, 64 }, { 400, 63 }, view));
    EXPECT(!may_show_image_cursor({ 128, 128 }, { 0, 0 }, { 673, 300 }, view));
    EXPECT(!may_show_image_cursor({ 33, 8 }, { 32, 0 }, { 10, 300 }, view));
}

TEST_CASE(huge_or_empty_pointer_is_never_shown)
{
    EXPECT(!may_show_image_cursor({ 129, 16 }, { 0, 0 }, { 400, 300 }, view));
    EXPECT(!may_show_image_cursor({ 16, 129 }, { 0, 0 }, { 400, 300 }, view));
    EXPECT(!may_show_image_cursor({ 0, 16 }, { 0, 0 }, { 400, 300 }, view));
}

TEST_CASE(hotspot_lies_within_the_image)
{
    EXPECT_EQ(image_cursor_hotspot_within({ 32, 32 }, { 5, 7 }), (Gfx::IntPoint { 5, 7 }));
    EXPECT_EQ(image_cursor_hotspot_within({ 32, 32 }, { -300, 500 }), (Gfx::IntPoint { 0, 31 }));
    EXPECT_EQ(image_cursor_hotspot_within({ 32, 32 }, { NumericLimits<int>::min(), NumericLimits<int>::max() }), (Gfx::IntPoint { 0, 31 }));
}
