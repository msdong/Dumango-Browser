/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibTest/TestCase.h>
#include <locale.h>
#include <LibWebView/OmniboxAnswer.h>

static void expect_result(StringView input, StringView result)
{
    auto answer = WebView::omnibox_answer_for(input);
    if (!answer.has_value()) {
        FAIL(ByteString::formatted("No answer for '{}'", input));
        return;
    }
    EXPECT_EQ(answer->result, result);
}

static void expect_no_answer(StringView input)
{
    auto answer = WebView::omnibox_answer_for(input);
    if (answer.has_value())
        FAIL(ByteString::formatted("Unexpected answer '{}' for '{}'", answer->result, input));
}

TEST_CASE(calculations)
{
    expect_result("12*7+3"sv, "87"sv);
    expect_result("2 + 3 × 4"sv, "14"sv);
    expect_result("(2+3)*4"sv, "20"sv);
    expect_result("10 / 4"sv, "2,5"sv);
    expect_result("3,5 * 2"sv, "7"sv);
    expect_result("2^10"sv, "1.024"sv);
    expect_result("2**3**2"sv, "512"sv);
    expect_result("-3^2"sv, "−9"sv);
    expect_result("0.1+0.2"sv, "0,3"sv);
    expect_result("sqrt(2)"sv, "1,414213562"sv);
    expect_result("√16"sv, "4"sv);
    expect_result("5!"sv, "120"sv);
    expect_result("200 + 10%"sv, "220"sv);
    expect_result("50%"sv, "0,5"sv);
    expect_result("2 * pi"sv, "6,283185307"sv);
    expect_no_answer("pi"sv);
}

TEST_CASE(large_and_small_numbers)
{
    expect_result("10^20"sv, "1 · 10²⁰"sv);
    expect_result("1/3000000"sv, "3,33333 · 10⁻⁷"sv);
    expect_result("1234567*1000"sv, "1.234.567.000"sv);
}

TEST_CASE(text_that_is_no_calculation)
{
    expect_no_answer("42"sv);
    expect_no_answer("wetter berlin"sv);
    expect_no_answer("2026-12-06"sv);
    expect_no_answer("0800-123456"sv);
    expect_no_answer("1.2.3"sv);
    expect_no_answer("https://example.com/1+1"sv);
    expect_no_answer("example.com"sv);
    expect_no_answer("1/0"sv);
    expect_no_answer("sqrt(-1)"sv);
    expect_no_answer("2+"sv);
    expect_no_answer("((((1"sv);
    expect_no_answer("171!"sv);
}

TEST_CASE(a_leading_equals_sign_asks_for_an_answer)
{
    expect_result("=2026-12-06"sv, "2.008"sv);
}

TEST_CASE(unit_conversions)
{
    expect_result("10 km in mi"sv, "6,213711922 mi"sv);
    expect_result("100 °F in °C"sv, "37,77777778 °C"sv);
    expect_result("0 c in f"sv, "32 °F"sv);
    expect_result("1 GiB in MB"sv, "1.073,741824 MB"sv);
    expect_result("5 kg to lb"sv, "11,02311311 lb"sv);
    expect_result("10 in in cm"sv, "25,4 cm"sv);
    expect_result("100 km/h in m/s"sv, "27,77777778 m/s"sv);
    expect_result("2*3 l in ml"sv, "6.000 ml"sv);
    expect_result("km in m"sv, "1.000 m"sv);
    expect_no_answer("10 km in kg"sv);
    expect_no_answer("-500 c in k"sv);
}

TEST_CASE(number_format)
{
    EXPECT_EQ(WebView::format_omnibox_number(0), "0"sv);
    EXPECT_EQ(WebView::format_omnibox_number(-1234.5), "−1.234,5"sv);
}

TEST_CASE(the_locale_of_the_process_does_not_matter)
{
    // NB: Qt sets the locale of the user, whose decimal separator can be a comma.
    auto* previous = setlocale(LC_NUMERIC, nullptr);
    ByteString saved = previous ? ByteString { previous } : ByteString { "C" };
    for (auto const* locale : { "de_DE.UTF-8", "de_DE.utf8", "de_DE", "fr_FR.UTF-8" }) {
        if (setlocale(LC_NUMERIC, locale))
            break;
    }
    auto answer = WebView::omnibox_answer_for("2.5 * 4 + 0.25"sv);
    EXPECT(answer.has_value());
    if (answer.has_value())
        EXPECT_EQ(answer->result, "10,25"sv);
    EXPECT_EQ(WebView::format_omnibox_number(87), "87"sv);
    EXPECT_EQ(WebView::format_omnibox_number(-1234.5), "−1.234,5"sv);
    EXPECT_EQ(WebView::format_omnibox_number(0.000123), "0,000123"sv);
    setlocale(LC_NUMERIC, saved.characters());
}
