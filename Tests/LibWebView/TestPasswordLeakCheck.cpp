/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibTest/TestCase.h>
#include <LibWebView/PasswordLeakCheck.h>

using WebView::PasswordLeakCheck;

TEST_CASE(hash_is_upper_case_sha1)
{
    EXPECT_EQ(PasswordLeakCheck::hash_of("password"sv), "5BAA61E4C9B93F3F0682250B6CF8331B7EE68FD8"sv);
    EXPECT_EQ(PasswordLeakCheck::hash_of(""sv), "DA39A3EE5E6B4B0D3255BFEF95601890AFD80709"sv);
    // UTF-8 bytes are hashed as they are.
    auto hash = PasswordLeakCheck::hash_of("Passwört"sv);
    EXPECT_EQ(hash.bytes_as_string_view().length(), 40u);
}

TEST_CASE(count_in_range_response)
{
    auto response = "0018A45C4D1DEF81644B54AB7F969B88D65:1\r\n"
                    "1E4C9B93F3F0682250B6CF8331B7EE68FD8:52256179\r\n"
                    "011053FD0102E94D6AE2F8B83D76FAF94F6:0\r\n"
                    "1E4C9B93F3F0682250B6CF8331B7EE68FD9:3"sv;
    EXPECT_EQ(PasswordLeakCheck::count_in_range_response("1E4C9B93F3F0682250B6CF8331B7EE68FD8"sv, response), 52256179u);
    EXPECT_EQ(PasswordLeakCheck::count_in_range_response("1e4c9b93f3f0682250b6cf8331b7ee68fd9"sv, response), 3u);
    // Padding lines carry a count of 0.
    EXPECT_EQ(PasswordLeakCheck::count_in_range_response("011053FD0102E94D6AE2F8B83D76FAF94F6"sv, response), 0u);
    EXPECT_EQ(PasswordLeakCheck::count_in_range_response("FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFF"sv, response), 0u);
    EXPECT_EQ(PasswordLeakCheck::count_in_range_response("1E4C9B93F3F0682250B6CF8331B7EE68FD8"sv, ""sv), 0u);
    EXPECT_EQ(PasswordLeakCheck::count_in_range_response("1E4C9B93F3F0682250B6CF8331B7EE68FD8"sv, "1E4C9B93F3F0682250B6CF8331B7EE68FD8:abc\n"sv), 0u);
}
