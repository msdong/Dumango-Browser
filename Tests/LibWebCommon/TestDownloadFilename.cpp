/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibTest/TestCase.h>
#include <LibWebCommon/Loader/DownloadFilename.h>

static ByteString sanitized(StringView name)
{
    return Web::sanitize_suggested_download_filename(name.to_byte_string());
}

TEST_CASE(keeps_ordinary_names)
{
    EXPECT_EQ(sanitized("Kontoauszug 2026-11.pdf"sv), "Kontoauszug 2026-11.pdf"sv);
    EXPECT_EQ(sanitized("Übersicht – März.xlsx"sv), "Übersicht – März.xlsx"sv);
    EXPECT_EQ(sanitized("dir/sub/report.csv"sv), "report.csv"sv);
}

TEST_CASE(removes_reordering_and_invisible_characters)
{
    // "rechnung" RLO "fdp.exe" would show as "rechnungexe.pdf".
    EXPECT_EQ(sanitized("rechnung" "\xe2\x80\xae" "fdp.exe"sv), "rechnungfdp.exe"sv);
    EXPECT_EQ(sanitized("a" "\xe2\x81\xa6" "b" "\xe2\x81\xa9" "c" "\xe2\x80\x8b" "\xe2\x80\x8f" "d.txt"sv), "abcd.txt"sv);
    EXPECT_EQ(sanitized("line\nbreak\t.txt"sv), "linebreak.txt"sv);
}

TEST_CASE(replaces_characters_windows_forbids)
{
    EXPECT_EQ(sanitized("notes.txt:evil.exe"sv), "notes.txt_evil.exe"sv);
    EXPECT_EQ(sanitized("a<b>c|d?e*f\"g.txt"sv), "a_b_c_d_e_f_g.txt"sv);
    EXPECT_EQ(sanitized("back\\slash.txt"sv), "back_slash.txt"sv);
}

TEST_CASE(trims_trailing_dots_and_hidden_names)
{
    EXPECT_EQ(sanitized("setup.exe. . ."sv), "setup.exe"sv);
    EXPECT_EQ(sanitized("  name.txt"sv), "name.txt"sv);
    EXPECT_EQ(sanitized(".bashrc"sv), "_bashrc"sv);
    EXPECT_EQ(sanitized("..."sv), "download"sv);
    EXPECT_EQ(sanitized("\xe2\x80\xae"sv), "download"sv);
    EXPECT_EQ(sanitized(""sv), "download"sv);
}

TEST_CASE(guards_windows_device_names)
{
    EXPECT_EQ(sanitized("CON"sv), "_CON"sv);
    EXPECT_EQ(sanitized("nul.txt"sv), "_nul.txt"sv);
    EXPECT_EQ(sanitized("com1.tar.gz"sv), "_com1.tar.gz"sv);
    EXPECT_EQ(sanitized("LPT9"sv), "_LPT9"sv);
    EXPECT_EQ(sanitized("console.txt"sv), "console.txt"sv);
    EXPECT_EQ(sanitized("com10.txt"sv), "com10.txt"sv);
}

TEST_CASE(replaces_invalid_utf8)
{
    EXPECT_EQ(sanitized("a\xff\xfe.bin"sv), "a__.bin"sv);
}
