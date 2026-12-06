/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibTest/TestCase.h>
#include <LibWeb/Painting/PrintPagination.h>

using Web::CSSPixels;

static Vector<int> starts(int document_height, int page_height, Vector<CSSPixels> forced = {}, Vector<CSSPixels> tops = {}, Vector<CSSPixels> bottoms = {}, size_t maximum = 100)
{
    Vector<int> result;
    for (auto start : Web::Painting::page_starts_for_printing(document_height, page_height, move(forced), move(tops), move(bottoms), maximum))
        result.append(start.to_int());
    return result;
}

TEST_CASE(a_short_document_is_one_page)
{
    EXPECT_EQ(starts(500, 1000), (Vector<int> { 0 }));
    EXPECT_EQ(starts(1000, 1000), (Vector<int> { 0 }));
    EXPECT_EQ(starts(0, 1000), (Vector<int> { 0 }));
}

TEST_CASE(a_long_document_without_lines_is_cut_at_the_page_height)
{
    EXPECT_EQ(starts(2500, 1000), (Vector<int> { 0, 1000, 2000 }));
}

TEST_CASE(a_page_ends_above_a_line_it_would_cut_through)
{
    // A line from 990 to 1010 moves the break up to 990, and the next page starts there.
    EXPECT_EQ(starts(1800, 1000, {}, { 970, 990 }, { 990, 1010 }), (Vector<int> { 0, 990 }));
    // A line that ends at the break is not cut.
    EXPECT_EQ(starts(1800, 1000, {}, { 980 }, { 1000 }), (Vector<int> { 0, 1000 }));
}

TEST_CASE(a_page_stays_more_than_half_full)
{
    // An image from 300 to 1200 is taller than what would be left of the page, so it is cut where the page ends.
    EXPECT_EQ(starts(1500, 1000, {}, { 300 }, { 1200 }), (Vector<int> { 0, 1000 }));
    // One that is taller than a page is cut anyway.
    EXPECT_EQ(starts(2500, 1000, {}, { 900 }, { 2100 }), (Vector<int> { 0, 1000, 2000 }));
}

TEST_CASE(forced_breaks_end_a_page)
{
    EXPECT_EQ(starts(1500, 1000, { 400 }), (Vector<int> { 0, 400, 1400 }));
    // A break at the very top of a page makes no empty page.
    EXPECT_EQ(starts(1500, 1000, { 0, 1000 }), (Vector<int> { 0, 1000 }));
}

TEST_CASE(the_page_count_is_limited)
{
    EXPECT_EQ(starts(100000, 1000, {}, {}, {}, 3).size(), 3u);
}
