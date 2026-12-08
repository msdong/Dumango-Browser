/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibHTTP/ClearSiteData.h>
#include <LibTest/TestCase.h>

using HTTP::ClearSiteDataTypes;

TEST_CASE(single_types)
{
    EXPECT_EQ(HTTP::parse_clear_site_data_header("\"cache\""sv), ClearSiteDataTypes::Cache);
    EXPECT_EQ(HTTP::parse_clear_site_data_header("\"cookies\""sv), ClearSiteDataTypes::Cookies);
    EXPECT_EQ(HTTP::parse_clear_site_data_header("\"storage\""sv), ClearSiteDataTypes::Storage);
    EXPECT_EQ(HTTP::parse_clear_site_data_header("\"executionContexts\""sv), ClearSiteDataTypes::ExecutionContexts);
}

TEST_CASE(lists_and_wildcard)
{
    EXPECT_EQ(HTTP::parse_clear_site_data_header("\"cookies\", \"storage\""sv), ClearSiteDataTypes::Cookies | ClearSiteDataTypes::Storage);
    // Two header fields arrive joined by a comma.
    EXPECT_EQ(HTTP::parse_clear_site_data_header("\"cache\",\"storage\""sv), ClearSiteDataTypes::Cache | ClearSiteDataTypes::Storage);
    EXPECT_EQ(HTTP::parse_clear_site_data_header("\"*\""sv), ClearSiteDataTypes::Cache | ClearSiteDataTypes::Cookies | ClearSiteDataTypes::Storage | ClearSiteDataTypes::ExecutionContexts);
}

TEST_CASE(unknown_types_are_ignored)
{
    EXPECT_EQ(HTTP::parse_clear_site_data_header("\"prefetchCache\", \"storage\""sv), ClearSiteDataTypes::Storage);
    EXPECT_EQ(HTTP::parse_clear_site_data_header("\"Storage\""sv), ClearSiteDataTypes::None);
}

TEST_CASE(invalid_values_name_nothing)
{
    // Types must be quoted strings.
    EXPECT_EQ(HTTP::parse_clear_site_data_header("cookies"sv), ClearSiteDataTypes::None);
    EXPECT_EQ(HTTP::parse_clear_site_data_header("\"cookies\", storage"sv), ClearSiteDataTypes::None);
    EXPECT_EQ(HTTP::parse_clear_site_data_header("\"cookies"sv), ClearSiteDataTypes::None);
    EXPECT_EQ(HTTP::parse_clear_site_data_header(""sv), ClearSiteDataTypes::None);
    EXPECT_EQ(HTTP::parse_clear_site_data_header("(\"cookies\")"sv), ClearSiteDataTypes::None);
}
