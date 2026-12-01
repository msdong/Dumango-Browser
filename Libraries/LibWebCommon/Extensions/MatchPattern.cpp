/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/ByteString.h>
#include <AK/Optional.h>
#include <LibURL/URL.h>
#include <LibWebCommon/Extensions/MatchPattern.h>

namespace Web::Extensions {

// https://developer.chrome.com/docs/extensions/develop/concepts/match-patterns: <scheme>://<host><path>, where the
// scheme is *, http, https, file, ws or wss, the host * or *.example.com or a host, and the path may hold *.
struct ParsedMatchPattern {
    StringView scheme;
    StringView host;
    StringView path;
};

static Optional<ParsedMatchPattern> parse_match_pattern(StringView pattern)
{
    auto scheme_end = pattern.find("://"sv);
    if (!scheme_end.has_value())
        return {};
    auto scheme = pattern.substring_view(0, *scheme_end);
    if (!scheme.is_one_of("*"sv, "http"sv, "https"sv, "file"sv, "ws"sv, "wss"sv))
        return {};
    auto rest = pattern.substring_view(*scheme_end + 3);
    auto path_start = rest.find('/');
    if (!path_start.has_value())
        return {};
    auto host = rest.substring_view(0, *path_start);
    auto path = rest.substring_view(*path_start);
    if (scheme != "file"sv && host.is_empty())
        return {};
    if (host.contains('*') && host != "*"sv && !(host.starts_with("*."sv) && !host.substring_view(2).contains('*')))
        return {};
    return ParsedMatchPattern { scheme, host, path };
}

bool match_pattern_is_valid(StringView pattern)
{
    return pattern == "<all_urls>"sv || parse_match_pattern(pattern).has_value();
}

bool glob_matches(StringView glob, StringView text)
{
    // NB: Only * is special, matching any run of characters.
    size_t glob_index = 0, text_index = 0;
    Optional<size_t> star, star_text;
    while (text_index < text.length()) {
        if (glob_index < glob.length() && glob[glob_index] == '*') {
            star = glob_index++;
            star_text = text_index;
        } else if (glob_index < glob.length() && glob[glob_index] == text[text_index]) {
            ++glob_index;
            ++text_index;
        } else if (star.has_value()) {
            glob_index = *star + 1;
            text_index = ++*star_text;
        } else {
            return false;
        }
    }
    while (glob_index < glob.length() && glob[glob_index] == '*')
        ++glob_index;
    return glob_index == glob.length();
}

bool match_pattern_matches(StringView pattern, URL::URL const& url)
{
    auto scheme = url.scheme();
    if (pattern == "<all_urls>"sv)
        return scheme.is_one_of("http"sv, "https"sv, "file"sv, "ws"sv, "wss"sv);
    auto parsed = parse_match_pattern(pattern);
    if (!parsed.has_value())
        return false;
    if (parsed->scheme == "*"sv ? !scheme.is_one_of("http"sv, "https"sv, "ws"sv, "wss"sv) : scheme != parsed->scheme)
        return false;
    if (scheme != "file"sv) {
        auto host = url.serialized_host().to_byte_string();
        if (parsed->host == "*"sv) {
            // Any host.
        } else if (parsed->host.starts_with("*."sv)) {
            auto domain = parsed->host.substring_view(2);
            if (!host.equals_ignoring_ascii_case(domain) && !host.ends_with(ByteString::formatted(".{}", domain), CaseSensitivity::CaseInsensitive))
                return false;
        } else if (!host.equals_ignoring_ascii_case(parsed->host)) {
            return false;
        }
    }
    auto path = url.serialize_path().to_byte_string();
    if (auto query = url.query(); query.has_value())
        path = ByteString::formatted("{}?{}", path, *query);
    return glob_matches(parsed->path, path);
}

}
