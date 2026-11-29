/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/LexicalPath.h>
#include <LibCore/File.h>
#include <LibTest/TestCase.h>
#include <LibWebView/CertificateTransparency.h>

// A log list as Google publishes it, with its signature.
static ByteBuffer read(StringView name)
{
    auto path = LexicalPath::join(CERTIFICATE_TRANSPARENCY_TEST_DATA ""sv, name).string();
    return MUST(MUST(Core::File::open(path, Core::File::OpenMode::Read))->read_until_eof());
}

TEST_CASE(a_log_list_signed_by_google_becomes_openssl_configuration)
{
    auto json = read("log_list.json"sv);
    auto signature = read("log_list.sig"sv);
    auto converted = WebView::CertificateTransparency::verify_and_convert(json, signature);
    EXPECT(!converted.is_error());
    auto text = converted.release_value();
    EXPECT(text.starts_with("# log_list_timestamp: "sv));
    EXPECT(text.contains("\nenabled_logs = log0,log1,"sv));
    EXPECT(text.contains("\n[log0]\ndescription = "sv));
}

TEST_CASE(a_changed_log_list_is_refused)
{
    auto json = read("log_list.json"sv);
    auto signature = read("log_list.sig"sv);

    // A log added by someone else breaks the signature.
    auto changed = MUST(ByteBuffer::copy(json));
    changed[changed.size() / 2] ^= 1;
    EXPECT(WebView::CertificateTransparency::verify_and_convert(changed, signature).is_error());

    auto broken_signature = MUST(ByteBuffer::copy(signature));
    broken_signature[0] ^= 1;
    EXPECT(WebView::CertificateTransparency::verify_and_convert(json, broken_signature).is_error());
}
