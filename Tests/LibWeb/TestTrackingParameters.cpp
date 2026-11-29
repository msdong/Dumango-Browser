/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibTest/TestCase.h>
#include <LibURL/Parser.h>
#include <LibWeb/Loader/TrackingParameters.h>

static String cleaned(StringView url)
{
    return Web::url_without_tracking(URL::Parser::basic_parse(url).release_value()).serialize();
}

TEST_CASE(tracking_parameters_go_and_the_others_stay)
{
    EXPECT_EQ(cleaned("https://example.com/article?id=5&utm_source=news&utm_medium=mail"sv), "https://example.com/article?id=5"sv);
    EXPECT_EQ(cleaned("https://example.com/?fbclid=abc"sv), "https://example.com/"sv);
    EXPECT_EQ(cleaned("https://example.com/?gclid=1&q=Suche&UTM_Campaign=x#teil"sv), "https://example.com/?q=Suche#teil"sv);
    EXPECT_EQ(cleaned("https://example.com/shop?colour=blue&size=m"sv), "https://example.com/shop?colour=blue&size=m"sv);
    // NB: A parameter that only starts like a tracking one stays.
    EXPECT_EQ(cleaned("https://example.com/?utmost=1&gclidx=2"sv), "https://example.com/?utmost=1&gclidx=2"sv);
}

TEST_CASE(redirect_links_lead_to_their_destination)
{
    EXPECT_EQ(cleaned("https://l.facebook.com/l.php?u=https%3A%2F%2Fexample.org%2Fseite%3Fa%3D1%26fbclid%3Dx&h=AT0"sv), "https://example.org/seite?a=1"sv);
    EXPECT_EQ(cleaned("https://www.google.com/url?sa=t&q=https://example.org/&usg=abc"sv), "https://example.org/"sv);
    EXPECT_EQ(cleaned("https://www.youtube.com/redirect?event=video&q=https%3A%2F%2Fexample.org%2F"sv), "https://example.org/"sv);
}

TEST_CASE(redirect_links_lead_nowhere_but_the_web)
{
    EXPECT_EQ(cleaned("https://l.facebook.com/l.php?u=javascript%3Aalert(1)"sv), "https://l.facebook.com/l.php?u=javascript%3Aalert(1)"sv);
    EXPECT_EQ(cleaned("https://l.facebook.com/l.php?u=file%3A%2F%2F%2Fetc%2Fpasswd"sv), "https://l.facebook.com/l.php?u=file%3A%2F%2F%2Fetc%2Fpasswd"sv);
    EXPECT_EQ(cleaned("https://www.google.com/search?q=https://example.org/"sv), "https://www.google.com/search?q=https://example.org/"sv);
}

TEST_CASE(other_schemes_are_left_alone)
{
    EXPECT_EQ(cleaned("file:///home/datei.html?utm_source=x"sv), "file:///home/datei.html?utm_source=x"sv);
}
