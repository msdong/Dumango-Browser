/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibTest/TestCase.h>
#include <LibWebView/PasswordExport.h>

static Vector<WebView::ImportedLogin> example_logins()
{
    return {
        { "https://bank.example"_string, "anna"_string, "korrekt-Pferd-Batterie-9"_string },
        { "https://mail.example"_string, ""_string, "ä€ß-unicode"_string },
    };
}

TEST_CASE(an_export_opens_with_its_password)
{
    auto logins = example_logins();
    auto file = MUST(WebView::encrypt_password_export(logins, "ein langes Passwort"sv));

    // Nothing of the logins is in the file as it is.
    StringView contents { file.bytes() };
    EXPECT(!contents.contains("bank.example"sv));
    EXPECT(!contents.contains("korrekt"sv));
    EXPECT(contents.contains("dumango-passwords"sv));

    auto opened = WebView::decrypt_password_export(file.bytes(), "ein langes Passwort"sv);
    EXPECT(!opened.is_error());
    auto const& restored = opened.value();
    EXPECT_EQ(restored.size(), 2uz);
    EXPECT_EQ(restored[0].origin, "https://bank.example"sv);
    EXPECT_EQ(restored[0].username, "anna"sv);
    EXPECT_EQ(restored[0].password, "korrekt-Pferd-Batterie-9"sv);
    EXPECT_EQ(restored[1].password, "ä€ß-unicode"sv);
}

TEST_CASE(an_export_does_not_open_with_another_password_or_when_changed)
{
    auto logins = example_logins();
    auto file = MUST(WebView::encrypt_password_export(logins, "ein langes Passwort"sv));

    auto wrong = WebView::decrypt_password_export(file.bytes(), "ein anderes Passwort"sv);
    EXPECT(wrong.is_error() && wrong.error() == WebView::PasswordExportError::WrongPassword);

    // A changed character of the encrypted data fails the cipher's check.
    auto changed = MUST(ByteBuffer::copy(file.bytes()));
    auto data_at = StringView { changed.bytes() }.find("\"data\":\""sv);
    EXPECT(data_at.has_value());
    auto& byte = changed[*data_at + 12];
    byte = byte == 'A' ? 'B' : 'A';
    auto tampered = WebView::decrypt_password_export(changed.bytes(), "ein langes Passwort"sv);
    EXPECT(tampered.is_error());
}

TEST_CASE(other_files_are_not_taken_for_an_export)
{
    for (auto contents : { ""sv, "url,username,password\n"sv, "{}"sv, "{\"format\":\"dumango-passwords\",\"version\":2}"sv, "[1,2]"sv }) {
        auto opened = WebView::decrypt_password_export(contents.bytes(), "ein langes Passwort"sv);
        EXPECT(opened.is_error() && opened.error() == WebView::PasswordExportError::NotAnExport);
    }
}

TEST_CASE(a_short_file_password_is_refused)
{
    auto logins = example_logins();
    EXPECT(WebView::encrypt_password_export(logins, "zu kurz"sv).is_error());
}
