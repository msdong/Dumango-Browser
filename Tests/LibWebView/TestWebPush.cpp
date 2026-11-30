/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Base64.h>
#include <LibTest/TestCase.h>
#include <LibWebView/WebPush.h>

static ByteBuffer from_base64url(StringView text)
{
    return MUST(decode_base64url(text));
}

// https://www.rfc-editor.org/rfc/rfc8291#appendix-A
TEST_CASE(the_example_of_the_rfc_decrypts)
{
    WebView::WebPushKeys keys {
        .private_key = from_base64url("q1dXpw3UpT5VOmu_cf_v6ih07Aems3njxI-JWgLcM94"sv),
        .public_key = from_base64url("BCVxsr7N_eNgVRqvHtD0zTZsEc6-VV-JvLexhqUzORcxaOzi6-AYWXvTBHm4bjyPjs7Vd8pZGH6SRpkNtoIAiw4"sv),
        .auth_secret = from_base64url("BTBZMqHH6r4Tts7J_aSIgg"sv),
    };
    auto body = from_base64url("DGv6ra1nlYgDCS1FRnbzlwAAEABBBP4z9KsN6nGRTbVYI_c7VJSPQTBtkgcy27mlmlMoZIIgDll6e3vCYLocInmYWAmS6TlzAC8wEqKK6PBru3jl7A_yl95bQpu6cVPTpK4Mqgkf1CXztLVBSt2Ks3oZwbuwXPXLWyouBWLVWGNWQexSgSxsj_Qulcy4a-fN"sv);
    auto plaintext = WebView::decrypt_web_push_message(body, keys);
    EXPECT(!plaintext.is_error());
    EXPECT_EQ(StringView { plaintext.value().bytes() }, "When I grow up, I want to be a watermelon"sv);

    // A changed byte, or another subscription's secret, opens nothing.
    auto changed = MUST(ByteBuffer::copy(body));
    changed[changed.size() - 1] ^= 1;
    EXPECT(WebView::decrypt_web_push_message(changed, keys).is_error());
    auto other = MUST(WebView::WebPushKeys::generate());
    EXPECT(WebView::decrypt_web_push_message(body, other).is_error());
}

TEST_CASE(new_keys_have_the_sizes_web_push_needs)
{
    auto keys = MUST(WebView::WebPushKeys::generate());
    EXPECT_EQ(keys.private_key.size(), 32uz);
    EXPECT_EQ(keys.public_key.size(), 65uz);
    EXPECT_EQ(keys.public_key[0], 0x04);
    EXPECT_EQ(keys.auth_secret.size(), 16uz);
    EXPECT(WebView::decrypt_web_push_message("kurz"sv.bytes(), keys).is_error());
}
