/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Optional.h>
#include <AK/StringView.h>
#include <AK/Vector.h>
#include <LibWebCommon/Export.h>

// https://developer.chrome.com/docs/extensions/reference/api/declarativeNetRequest#property-RuleCondition-urlFilter
namespace Web::Extensions::NetRequest {

enum class LeftAnchor : u8 {
    None,
    Start,
    Domain,
};

// A urlFilter without its anchors, in lower case unless it is case-sensitive.
struct ParsedUrlFilter {
    LeftAnchor left { LeftAnchor::None };
    bool right_anchored { false };
    StringView body;
};
WEBCOMMON_API ParsedUrlFilter parse_url_filter(StringView filter);

// Where the host of a serialized URL starts and ends.
struct HostSpan {
    size_t start { 0 };
    size_t end { 0 };
};

// Whether a URL, serialized without its fragment, matches a filter.
WEBCOMMON_API bool url_filter_matches(ParsedUrlFilter const&, StringView url, HostSpan host);

// The words that requests are looked up by: runs of letters and digits, which a filter's word must be all of.
WEBCOMMON_API u32 token_hash(StringView);
WEBCOMMON_API void for_each_token(StringView lower_case_url, Function<void(StringView)> const&);
// The word of a filter that every URL it matches holds as a whole word, the longest and least common one.
WEBCOMMON_API Optional<StringView> indexing_token(ParsedUrlFilter const&);
// A piece of text that every URL a regular expression matches holds, in lower case.
WEBCOMMON_API Optional<String> regex_required_literal(StringView regex);

}
