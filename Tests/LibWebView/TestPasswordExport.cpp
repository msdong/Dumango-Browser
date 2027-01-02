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

// A password-protected export as Bitwarden writes it, made with another implementation of the same steps.
static constexpr auto bitwarden_pbkdf2_export = R"({"encrypted": true, "passwordProtected": true, "salt": "c2FsdHNhbHRzYWx0MTIzNA==", "kdfType": 0, "kdfIterations": 5000, "encKeyValidation_DO_NOT_EDIT": "2.AAECAwQFBgcICQoLDA0ODw==|zBIVmqdR1zbI222xOcdMrhWShK4mN5iKKulKpAwVdBRyfXho3xyfdfAcL5hlK9Fu|g+hwVcgDO4ffg8c2plf4hog1gc5EoNlFDp4lIwyTzgU=", "data": "2.EBESExQVFhcYGRobHB0eHw==|TTe1MN3f5xzDE+ilOCsNhUbQ4JBFwn/IUMKAXFUYNRG50sXPulwU4nrXJjD1VMRX8NZ2ZkcIH2JC3dPI+cEQJLLW/1YNi5lLTVHRYY6EW6In/SbA68zFinzhq/0B1Eq9ba5vG0eohlmO0CXx/yfy4ZRvf5z1V3wONYJBkCstaZO/S3zO+EeINi6AX8bWO6FM1rjxb4TsVuST9cNJQKZSNWHassJSk4Syo5eIc7DOD4mlIe8jYNnUCM8oG8np5eF8YHQWz12ZCGL5nvFiraXHBs9MLxM1SlFJYeeEMx9Dv02Ep+N7qlZIuFZKuYUq3e6w1/jsz1s1gpSStGQx4PgjhrzHWuCli+okX75VSajUacmWgmL9jjcHwHtzsPtyfbXwE/F4V4EEo0PXV1y11YfbZVIEwZ4rma0ltY+v8MiDZtVawNn2s7pRdLeGh8xT2a9V|J+Cy4Hl5hucSsnDdyKXE/ctmQuSI1N4jOtu0ganG9xI="})"sv;

TEST_CASE(a_bitwarden_export_opens_with_its_password)
{
    auto file = bitwarden_pbkdf2_export.bytes();
    EXPECT(WebView::is_bitwarden_export(file));
    EXPECT(WebView::decrypt_password_export(file, "ein langes Passwort"sv).is_error());
    EXPECT_EQ(WebView::decrypt_bitwarden_export(file, "ein anderes Passwort"sv).error(), WebView::PasswordExportError::WrongPassword);

    auto opened = WebView::decrypt_bitwarden_export(file, "ein langes Passwort"sv);
    EXPECT(!opened.is_error());
    // A note and an address of an app are left out; the website's address becomes its origin.
    EXPECT_EQ(opened.value().size(), 1uz);
    EXPECT_EQ(opened.value()[0].origin, "https://bank.example"sv);
    EXPECT_EQ(opened.value()[0].username, "anna"sv);
    EXPECT_EQ(opened.value()[0].password, "korrekt-Pferd-Batterie-9"sv);
}

TEST_CASE(a_bitwarden_export_of_ours_opens_again)
{
    auto logins = example_logins();
    auto file = MUST(WebView::encrypt_bitwarden_export(logins, "ein langes Passwort"sv));
    StringView contents { file.bytes() };
    EXPECT(!contents.contains("bank.example"sv));
    EXPECT(!contents.contains("korrekt"sv));
    EXPECT(contents.contains("\"kdfType\":1"sv));
    EXPECT(WebView::is_bitwarden_export(file));

    auto opened = WebView::decrypt_bitwarden_export(file, "ein langes Passwort"sv);
    EXPECT(!opened.is_error());
    EXPECT_EQ(opened.value().size(), 2uz);
    EXPECT_EQ(opened.value()[1].origin, "https://mail.example"sv);
    EXPECT_EQ(opened.value()[1].password, "ä€ß-unicode"sv);
    EXPECT_EQ(WebView::decrypt_bitwarden_export(file, "falsches Passwort!"sv).error(), WebView::PasswordExportError::WrongPassword);
}

TEST_CASE(a_hostile_bitwarden_export_is_not_opened)
{
    // Too much memory for Argon2id, and a changed MAC.
    auto greedy = R"({"encrypted":true,"passwordProtected":true,"salt":"x","kdfType":1,"kdfIterations":3,"kdfMemory":100000,"kdfParallelism":4,"encKeyValidation_DO_NOT_EDIT":"2.a|b|c","data":"2.a|b|c"})"sv;
    EXPECT_EQ(WebView::decrypt_bitwarden_export(greedy.bytes(), "ein langes Passwort"sv).error(), WebView::PasswordExportError::NotAnExport);
    auto changed = MUST(String::from_utf8(bitwarden_pbkdf2_export)).to_byte_string().replace("J+Cy4Hl5"sv, "K+Cy4Hl5"sv);
    EXPECT(WebView::decrypt_bitwarden_export(changed.bytes(), "ein langes Passwort"sv).is_error());
}

TEST_CASE(a_csv_export_cannot_run_formulas)
{
    Vector<WebView::ImportedLogin> logins {
        { "https://bank.example"_string, "anna"_string, "=HYPERLINK(\"x\")"_string },
    };
    auto csv = WebView::password_export_csv(logins);
    EXPECT_EQ(StringView { csv.bytes() }, "name,url,username,password\r\n\"bank.example\",\"https://bank.example\",\"anna\",\"'=HYPERLINK(\"\"x\"\")\"\r\n"sv);
}

static ByteString exported_password_field(String password)
{
    Vector<WebView::ImportedLogin> logins { { "https://bank.example"_string, "anna"_string, move(password) } };
    auto csv = WebView::password_export_csv(logins);
    auto text = StringView { csv.bytes() };
    auto before = "name,url,username,password\r\n\"bank.example\",\"https://bank.example\",\"anna\","sv;
    VERIFY(text.starts_with(before) && text.ends_with("\r\n"sv));
    return text.substring_view(before.length(), text.length() - before.length() - 2);
}

TEST_CASE(a_csv_export_guards_formulas_behind_blanks)
{
    EXPECT_EQ(exported_password_field(" =1+1"_string), "\"' =1+1\""sv);
    EXPECT_EQ(exported_password_field("\n=1+1"_string), "\"'\n'=1+1\""sv);
    EXPECT_EQ(exported_password_field("\u00a0@SUM(1)"_string), "\"'\u00a0@SUM(1)\""sv);
    EXPECT_EQ(exported_password_field("\ufeff\u200b-1"_string), "\"'\ufeff\u200b-1\""sv);
    EXPECT_EQ(exported_password_field("\uff1d1+1"_string), "\"'\uff1d1+1\""sv);
}

TEST_CASE(a_csv_export_guards_formulas_behind_separators)
{
    EXPECT_EQ(exported_password_field("x;=cmd|' /C calc'!A0;y"_string), "\"x;'=cmd|' /C calc'!A0;y\""sv);
    EXPECT_EQ(exported_password_field("x; +1"_string), "\"x;' +1\""sv);
    EXPECT_EQ(exported_password_field("x;\"=1\""_string), "\"x;'\"\"=1\"\"\""sv);
    EXPECT_EQ(exported_password_field("x\r\n@A1"_string), "\"x\r'\n'@A1\""sv);
    EXPECT_EQ(exported_password_field("x\t=1"_string), "\"x\t'=1\""sv);
}

TEST_CASE(a_csv_export_leaves_other_passwords_as_they_are)
{
    EXPECT_EQ(exported_password_field("a=b+c-d@e"_string), "\"a=b+c-d@e\""sv);
    EXPECT_EQ(exported_password_field("gr\u00fc\u00dfe;1 \U0001f600, \"x\""_string), "\"gr\u00fc\u00dfe;1 \U0001f600, \"\"x\"\"\""sv);
    EXPECT_EQ(exported_password_field(" abc "_string), "\" abc \""sv);
}
