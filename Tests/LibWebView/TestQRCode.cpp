/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/StringBuilder.h>
#include <LibTest/TestCase.h>
#include <LibWebView/QRCode.h>

// Reference codes made with another, independent QR encoder for the same text, mask and error correction. Each row of
// modules is written in hexadecimal, dark as 1, padded with light modules to whole digits.
struct Vector_ {
    StringView prefix;
    char repeated;
    size_t repeat_count;
    u8 mask;
    int version;
    WebView::QRCode::ErrorCorrection error_correction;
    StringView rows;
};

static constexpr Vector_ vectors[] = {
    { "https://example.com/"sv, ' ', 0, 0, 2, WebView::QRCode::ErrorCorrection::Quartile,
        "fecf3f8 828ba08 bad9ae8 baf32e8 bab72e8 823f208 feaabf8 00be800 6b0faf8 8db0208 135c1b8 f01fc10 e2dae58 "
        "744ce48 bf1cb38 60a5890 aa65fc0 00dd8d8 feb1ad8 82728d0 baeafd8 ba071e0 bae8888 828ead0 fe5ff18 "sv },
    { "https://dumango.example/settings?tab=privacy"sv, ' ', 0, 3, 4, WebView::QRCode::ErrorCorrection::Quartile,
        "fe71793f8 82902b208 bac951ae8 ba20032e8 ba6b0a2e8 82233c208 feaaaabf8 00694a000 7651ec030 399dbd368 8f79c1fd8 "
        "24813a348 3ff43adc0 854ff6d10 138d1ca40 7ca096ee0 26018d6a0 89fe0bec8 077fe81b0 554249c90 375a55468 f160d9668 "
        "3265e7758 780052c50 8ad502fd8 00b4358c0 fe7bf3a90 82c1a78f0 ba3d5ffb8 ba9e69158 ba83a7f20 82a552d88 fe107d2a0 "sv },
    { "https://www.example.org/"sv, 'a', 120, 5, 8, WebView::QRCode::ErrorCorrection::Medium,
        "fe21c2aaa8bf8 82b062a02fa08 babacd9aa1ae8 bab8bef9fd2e8 ba5747e71c2e8 820e76206e208 feaaaaaaaabf8 "
        "00a8062a81000 82836fe71de70 a1c63bfffffa0 e22130b06a018 95ae440b800d8 8bba3caaab4d8 5cf8ffd7dd310 "
        "ba600eb1ea018 798fd42222a68 520e8dc71df60 09fa51d75d740 db9babdddcde8 e847040e843d8 8e6a0fc55ee28 "
        "3c8b3bfbfbf20 6fa0d7f06af98 08d8462a818d8 fadf36aaaaad8 d8f696375c880 dff573f06bf98 54676a82230f8 "
        "33b674871dae8 f15bc356cc700 5f31093c55aa8 9480a12a81848 3e414c071dce8 d83419fffede0 13d915d06b358 "
        "b527a2ace7858 fff75768ed718 9442d3d75c700 46c053d06bf18 71570a82230f8 e30eafe71dfe8 00fb92375d880 "
        "fe686abddcaa8 8261022a918d8 ba4423e61cfe8 ba41703ffe338 ba4cadd17a700 8264dd8a81648 fee053eaabdc8 "sv },
    { "https://www.example.org/path/"sv, 'b', 250, 6, 12, WebView::QRCode::ErrorCorrection::Medium,
        "feae0fca3333313f8 82e2a1682c1ac0a08 bad6d09a655c12ae8 ba7cf2a0f9bbdb2e8 ba8a9de7f7a178ae8 82347e023ac1ee208 "
        "feaaaaaaaaaaaabf8 00313ec626b06b000 9f9ba893fe85e9cb8 015d389be66667e20 ce17903cb94f94780 5861a7aab06b06740 "
        "5f29c7b4cccccd6d8 401feed342f42ec68 ea832b514f94f98e8 fd57ec8e222222a60 562e44fde85e84690 290e0bbef42f43740 "
        "cee111f5dddddd588 3459614706b06b828 3be733105e85e9df8 8da25d1a666667e20 07dc93bcf94f94780 19e7abaab06b06340 "
        "0f6d7b34cccccd4d8 7486dfd342f42ec68 2a6ad0514f94f9ce8 1d74fa8e232332a60 7650e8f5e85e84690 f9299c30fd26d3718 "
        "0fe80073fc5ccdfd8 48c1e05a26b06a8b0 2ae63396be85e9af8 e8bbd51e2666668a0 7fcc925ff94f94f80 2d773b2e142b419c0 "
        "0a747a9368aa89f58 b11f4772a6b46abe8 1e780f55af94f9a68 3985320a8222238e0 42f4ccfa485e84410 d08dbc3e142f43080 "
        "370e0271fdddddbc8 7503e62306b06a3a8 2fa053d73e85e9678 f17bd57b2666679a0 7a6eb678194f94900 d4131d6f906b079c0 "
        "034df0936ccccdf58 b8d81f32a2f42e9c8 13206475af94f9248 f54ef0ca8222234e0 c2eeecda485e84d50 1cb75cff142f43080 "
        "363bac513dddddb48 90e26283a6b06a2a8 6b48a6b3fe85e9ff8 00a415de2666668a0 fe9ea61eb94f95a80 82d420ee207b168c0 "
        "bac3660beccccdfd8 ba981f0112ec3f060 ba38fd6a560d605f8 825fe048622222668 fee7f45ae85e84f80 "sv },
    { "https://www.example.org/long/"sv, 'c', 900, 2, 25, WebView::QRCode::ErrorCorrection::Medium,
        "fe44a6d4d982f40f40f42f42f463f8 82622d3eea805eddedde85e85eca08 bae5843947d7a10a10a17a17a13ae8 "
        "baae24018b650bd8b98bd0bd0b82e8 baa4a657f9d2f4ff42f43f42f462e8 82a22dbe2a90568dec5ea3e85eb208 "
        "feaaaaaaaaaaaaaaaaaaaaaaaaabf8 008584ba2787a88a17a16217a16000 be2e44a7eb351bf8bd0bbedc0bdbe0 "
        "04a4c790d9d8ed2f42f46f037431a8 bba24c18fa945785e85ec5c9de8e50 1d05a51d57e1a87a17a13a36a164f8 "
        "36ae05a78b351ad0bd0b90bd8bdb00 c4a4a710c9d8ed2f42f46f62f411a8 bba26d18fa945f85e85ec5e85ece50 "
        "dd05e49d57e1a07a17a11a17a104f8 76ae45a789350ad0dd13d0bd0bdb00 04a48690cfdaf52f02ec0f42f451a8 "
        "fba26d18fe905f85c856a5e85e8e50 5d04449d53e7a07a37a97a17a124f8 36ae85a78d350ad0dd1b90bd0bdb00 "
        "44a56690c9daf52f02ec6f42f431a8 7ba22d0efc905f85c85ec5e85e8e50 1504649d55e7a07a37a13a17a164f8 "
        "76ae85af89350ad0bd0b90bd0bdb00 40a56688c9daf52f42f46f42f431a8 ffba2d0cfe905f85e85ec5e84e8e50 "
        "191c648357e7a07a17a13a17a164f8 76bc85bf8f350b50bd0b90bd0bdb00 40b76286cfdaf42f42f46f42e431a8 "
        "ffba291ffb105ffde85effe8568fc8 188e62863667a08a17a16217a968f8 7aa085baaeb50aa8bd0baabd1dca80 "
        "48b362962e5af48f42f42342e838a0 ffa8291bfb105ffde85effe85c9fd8 19986288f667a00217a12417a36668 "
        "772685b7cef50af8bd0adabd0ddc98 40b7629d0e7af45542f41142f42b28 f6a6391ad3105e29e85f6de85a91d0 "
        "1d907a8cfe67a18417a02017a16678 733e9db5d6f50af8bd0b5cbd0bdc80 4cab629d0e7af55542f41742f42b28 "
        "fea6391ac3105e29685ee9e85e91d0 1d927a8cee67a18497a12417a16478 733e9db5c6f50af9bd0ddabd0bd880 "
        "4dab629d6e7af556c2f01142f42d28 fea6391ab3105e2d685cefe85e95d0 1d92fa8cd667a18297a32417a06078 "
        "735f9db5a6f50af9bd0fdabd0adc80 4dca629d467af556c2f41142f4af28 ee86d91abb105e2de85aefe85f11d0 "
        "3dd31a8cce77a18217a12417a06678 135e1d95b6fd0cf8bd0bdb3d0b5c80 ad8be2dd2e72f15742f41142d42b28 "
        "2ea6d97abb105c2de85eef681e91d0 3db39aecae77a38217a12497c16678 1ffe1d97f0fd0cf8bd0bffbd4bdf80 "
        "a8eb62de2872f18f42f462c2f428a8 2aa6d9bebc905dade85eebe85e8ad0 38f39a4e2877a28a17a12217e168f8 "
        "1f9f1c93f17d0af8bd0bbebd0bdf80 a10ae3dfc972f4ff42f41b42f43ca8 2fa6d9dd5d905f55f01ef1e85e9350 "
        "3c939a2c8877a1aa07814e17a169f8 1f9f1cd0f1fd0a00b50ba4bd0bc600 a10ae3bfa8f2f4ff42d41b42f43ca8 "
        "2fa6c1bd5d105f55f01ef1e85e9370 3c93824a8977a1aa07c14e17a168b8 1f9904d5f07d0a00b56ba4bd0bc660 "
        "a10cfbbfa872f4ff42f41b42f43d28 2fa4c9bb5c90df55e85ef1e85e93f0 3c91824b097721aa17a14e17a16978 "
        "1f991ad5f17c0a00bd0ba4a30bc680 a90cf3bf297354ff42f41b4ef43da8 27a4d5ba5c909f55e85ef1f25e92d0 "
        "3c91844b097741aa17a14e05a169f8 179916d5f17c0a00bd0ba4b10bc600 a90cf1be297354ff42f41b40f43ca8 "
        "07a4d1abdc901f55e85ef1e85e9350 0c918053897fc1aa17a14e13a169f8 171916c5f1150a00ba0ba4bd0bd600 "
        "898cfbb7294af4ff47740b42f43ca8 1facd7abfc905ffdeadebfe85e8fd0 088982522947a08a15216217a168f8 "
        "2a9914c2b1750ba8ba0beabd0bda80 8884fbb22942f58f47746342f428a8 3facd6affcb05efdeadebfe85e8fd0 "
        "250984d14967a05215217817a16378 3f99144111550ba8ba0bbebd0bd980 9524fa33e902f48743744d42f43628 "
        "0a8cd6af3c88477de85e93e85e9cd0 25e984d14957b05217a16016a17378 0f991501113b03a8bd0bb6bd0bc180 "
        "b424da13e946f48742f44563f43e28 0a8cd7ef248a477de85e9ba8de8cd0 2569a5711935b05217a17077217378 "
        "cf993481093b03a8bd0baedc0ba180 f5249b139146f48742f44563747e28 ca8cd76f248a5f7de85e9be85eacd0 "
        "e569c5711935a03217a17057a15378 8f9974810b3d0be8bd0baebd0bc180 b524ba939542f4af62ec4542f43e28 "
        "8a8cf76f22885f55a8469be85eccd0 2569c5711937a02277b17017a13378 8f9914810d3d0bf0bd03aebd0bc180 "
        "b525ba939742f4af62f40542f43e28 ae8c976f24885f55a85ebbe85e8cd0 2569c5691b37a04277a11017a17378 "
        "6399149fe93d0bf8bd0bbebd0bcf80 00a5ba823742f58f42f46342f438a8 fe1c977aa2885eade85eebe84e9ad0 "
        "82f1c5723d37a18a17a12217a168f8 ba811283ef3d0bf8bd0bbebd0bcf80 babfb8851142f43742f42f42ec21a0 "
        "ba9e956f85085e85e85e85e8469e40 827bc17b3bb7a17a17a13a17b174e0 fe9312990ebd0bd0bd0bd0bd03cb10 "sv },
};

static ByteString row_in_hex(WebView::QRCode const& code, int y)
{
    StringBuilder bits;
    for (int x = 0; x < code.size(); ++x)
        bits.append(code.module(x, y) ? '1' : '0');
    while (bits.length() % 4 != 0)
        bits.append('0');
    auto text = bits.to_byte_string();
    StringBuilder hex;
    for (size_t i = 0; i < text.length(); i += 4) {
        int digit = 0;
        for (size_t j = 0; j < 4; ++j)
            digit = digit * 2 + (text[i + j] == '1' ? 1 : 0);
        hex.append("0123456789abcdef"[digit]);
    }
    return hex.to_byte_string();
}

TEST_CASE(codes_match_an_independent_encoder)
{
    for (auto const& vector : vectors) {
        StringBuilder text;
        text.append(vector.prefix);
        for (size_t i = 0; i < vector.repeat_count; ++i)
            text.append(vector.repeated);
        auto bytes = text.to_byte_string();

        auto code = WebView::QRCode::encode(bytes.bytes(), WebView::QRCode::ErrorCorrection::Medium, vector.mask);
        EXPECT(code.has_value());
        if (!code.has_value())
            continue;
        EXPECT_EQ(code->version(), vector.version);
        EXPECT(code->error_correction() == vector.error_correction);
        EXPECT_EQ(code->size(), vector.version * 4 + 17);

        auto rows = vector.rows.split_view(' ');
        EXPECT_EQ(rows.size(), static_cast<size_t>(code->size()));
        for (int y = 0; y < code->size() && static_cast<size_t>(y) < rows.size(); ++y)
            EXPECT_EQ(row_in_hex(*code, y), rows[y]);
    }
}

TEST_CASE(the_mask_is_chosen_when_none_is_given)
{
    auto code = WebView::QRCode::encode("https://example.com/"sv.bytes());
    EXPECT(code.has_value());
    EXPECT(code->mask() < 8);
    EXPECT(!code->module(-1, 0));
    EXPECT(!code->module(0, code->size()));
}

TEST_CASE(too_much_data_fails)
{
    ByteString huge = ByteString::repeated('x', 3000);
    EXPECT(!WebView::QRCode::encode(huge.bytes()).has_value());
    EXPECT(!WebView::QRCode::encode("x"sv.bytes(), WebView::QRCode::ErrorCorrection::Medium, 8).has_value());
}
