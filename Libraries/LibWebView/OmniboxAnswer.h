/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Optional.h>
#include <AK/String.h>
#include <AK/StringView.h>
#include <LibWebView/Export.h>

namespace WebView {

// An answer the address field shows right away for what was typed, worked out on this device: the result of a
// calculation such as "12*7+3" or "sqrt(2)", or a conversion of units such as "10 km in mi" or "70 °F in °C". Nothing
// is sent anywhere for it.
struct OmniboxAnswer {
    enum class Kind : u8 {
        Calculation,
        UnitConversion,
    };

    Kind kind { Kind::Calculation };
    // What was worked out, written out as it was understood, such as "12 × 7 + 3" or "10 km in Meilen".
    String question;
    // The result as the user reads it, with German number formatting, such as "87" or "6,21371 mi".
    String result;
    // The result alone, as it is copied, such as "87" or "6,21371".
    String value;
};

WEBVIEW_API Optional<OmniboxAnswer> omnibox_answer_for(StringView input);

// Formats a number the way the answers show it: German decimal comma, a dot between thousands, at most ten
// significant digits, and powers of ten for very large or small numbers.
WEBVIEW_API String format_omnibox_number(double);

}
