/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibTest/TestCase.h>
#include <LibURL/Parser.h>
#include <LibWebView/BrowsingSession.h>
#include <LibWebView/Utilities.h>

static ByteString reason_for(StringView url, WebView::IsPrivate is_private = WebView::IsPrivate::No)
{
    return WebView::sleep_inhibition_reason("Ton wird abgespielt"sv, URL::Parser::basic_parse(url).release_value(), is_private);
}

TEST_CASE(names_the_site)
{
    EXPECT_EQ(reason_for("https://www.example.com/watch?v=1"sv), "Ton wird abgespielt (www.example.com)"sv);
    EXPECT_EQ(reason_for("http://localhost:8080/"sv), "Ton wird abgespielt (localhost)"sv);
}

TEST_CASE(leaves_out_the_site_of_a_private_page)
{
    EXPECT_EQ(reason_for("https://www.example.com/"sv, WebView::IsPrivate::Yes), "Ton wird abgespielt"sv);
}

TEST_CASE(leaves_out_a_url_without_a_host)
{
    EXPECT_EQ(reason_for("about:blank"sv), "Ton wird abgespielt"sv);
    EXPECT_EQ(reason_for("data:text/html,hello"sv), "Ton wird abgespielt"sv);
    EXPECT_EQ(reason_for("blob:https://www.example.com/0f5c2f9e-7d3b-4e5a-9c1d-2b6a8f3e4d10"sv), "Ton wird abgespielt"sv);
    EXPECT_EQ(reason_for("file:///media/video.webm"sv), "Ton wird abgespielt"sv);
}
