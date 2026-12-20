/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/CharacterTypes.h>
#include <AK/Function.h>
#include <AK/String.h>
#include <AK/StringBuilder.h>
#include <LibWebCommon/Extensions/NetRequestUrlFilter.h>

namespace Web::Extensions::NetRequest {

ParsedUrlFilter parse_url_filter(StringView filter)
{
    ParsedUrlFilter parsed;
    if (filter.starts_with("||"sv)) {
        parsed.left = LeftAnchor::Domain;
        filter = filter.substring_view(2);
    } else if (filter.starts_with('|')) {
        parsed.left = LeftAnchor::Start;
        filter = filter.substring_view(1);
    }
    if (filter.ends_with('|')) {
        parsed.right_anchored = true;
        filter = filter.substring_view(0, filter.length() - 1);
    }
    parsed.body = filter;
    return parsed;
}

// "^" stands for any character but a letter, a digit or one of "_-.%", or for the end of the URL.
static bool is_separator(char c)
{
    return !is_ascii_alphanumeric(c) && c != '_' && c != '-' && c != '.' && c != '%';
}

// Whether the pattern matches the start of the text, or all of it when it is right-anchored. A "*" takes any run of
// characters; the last one is tried with ever longer runs, which needs no more than one pass for each.
static bool glob_matches(StringView pattern, StringView text, bool right_anchored)
{
    size_t p = 0;
    size_t t = 0;
    Optional<size_t> star_pattern;
    size_t star_text = 0;
    while (true) {
        if (p == pattern.length()) {
            if (!right_anchored || t == text.length())
                return true;
        } else if (pattern[p] == '*') {
            star_pattern = p++;
            star_text = t;
            continue;
        } else if (t < text.length() && (pattern[p] == '^' ? is_separator(text[t]) : pattern[p] == text[t])) {
            ++p;
            ++t;
            continue;
        } else if (t == text.length() && pattern[p] == '^') {
            ++p;
            continue;
        }
        if (!star_pattern.has_value() || star_text >= text.length())
            return false;
        p = *star_pattern + 1;
        t = ++star_text;
    }
}

bool url_filter_matches(ParsedUrlFilter const& filter, StringView url, HostSpan host)
{
    auto const& body = filter.body;
    switch (filter.left) {
    case LeftAnchor::Start:
        return glob_matches(body, url, filter.right_anchored);
    case LeftAnchor::Domain:
        for (size_t position = host.start; position < host.end; ++position) {
            if (position != host.start && url[position - 1] != '.')
                continue;
            if (glob_matches(body, url.substring_view(position), filter.right_anchored))
                return true;
        }
        return false;
    case LeftAnchor::None:
        break;
    }

    size_t literal_length = 0;
    while (literal_length < body.length() && body[literal_length] != '*' && body[literal_length] != '^')
        ++literal_length;
    if (literal_length == 0) {
        if (body.starts_with('*'))
            return glob_matches(body, url, filter.right_anchored);
        for (size_t position = 0; position <= url.length(); ++position) {
            if (glob_matches(body, url.substring_view(position), filter.right_anchored))
                return true;
        }
        return false;
    }
    auto literal = body.substring_view(0, literal_length);
    size_t from = 0;
    while (from <= url.length()) {
        auto found = url.find(literal, from);
        if (!found.has_value())
            return false;
        if (glob_matches(body, url.substring_view(*found), filter.right_anchored))
            return true;
        from = *found + 1;
    }
    return false;
}

u32 token_hash(StringView token)
{
    u32 hash = 2166136261u;
    for (auto c : token) {
        hash ^= static_cast<u8>(c);
        hash *= 16777619u;
    }
    return hash;
}

void for_each_token(StringView url, Function<void(StringView)> const& callback)
{
    size_t start = 0;
    for (size_t i = 0; i <= url.length(); ++i) {
        if (i < url.length() && is_ascii_alphanumeric(url[i]))
            continue;
        if (i - start >= 2)
            callback(url.substring_view(start, i - start));
        start = i + 1;
    }
}

Optional<StringView> indexing_token(ParsedUrlFilter const& filter)
{
    static constexpr Array common = { "http"sv, "https"sv, "www"sv, "com"sv, "net"sv, "org"sv, "html"sv, "js"sv };
    auto const& body = filter.body;
    Optional<StringView> best;
    bool best_is_common = true;
    size_t start = 0;
    for (size_t i = 0; i <= body.length(); ++i) {
        if (i < body.length() && is_ascii_alphanumeric(body[i]))
            continue;
        auto length = i - start;
        bool bounded_left = start > 0 ? body[start - 1] != '*' : filter.left != LeftAnchor::None;
        bool bounded_right = i < body.length() ? body[i] != '*' : filter.right_anchored;
        if (length >= 2 && bounded_left && bounded_right) {
            auto token = body.substring_view(start, length);
            bool is_common = common.contains_slow(token);
            if (!best.has_value() || (best_is_common && !is_common) || (is_common == best_is_common && length > best->length())) {
                best = token;
                best_is_common = is_common;
            }
        }
        start = i + 1;
    }
    return best;
}

Optional<String> regex_required_literal(StringView regex)
{
    StringBuilder current;
    String best;
    int depth = 0;
    auto finish_run = [&] {
        if (current.length() > best.bytes().size())
            best = MUST(current.to_string());
        current.clear();
    };
    auto is_quantifier = [](char c) { return c == '?' || c == '*' || c == '{'; };
    for (size_t i = 0; i < regex.length(); ++i) {
        auto c = regex[i];
        Optional<char> literal;
        if (c == '\\' && i + 1 < regex.length()) {
            auto next = regex[++i];
            if (!is_ascii_alphanumeric(next))
                literal = next;
        } else if (c == '[') {
            while (i < regex.length() && regex[i] != ']')
                i += regex[i] == '\\' ? 2 : 1;
        } else if (c == '(') {
            ++depth;
        } else if (c == ')') {
            --depth;
        } else if (c == '|') {
            if (depth == 0)
                return {};
        } else if (!".^$+*?{}"sv.contains(c)) {
            literal = c;
        }
        bool optional = i + 1 < regex.length() && is_quantifier(regex[i + 1]);
        if (literal.has_value() && depth == 0 && !optional) {
            current.append(to_ascii_lowercase(*literal));
            if (i + 1 < regex.length() && regex[i + 1] == '+')
                finish_run();
            continue;
        }
        finish_run();
    }
    finish_run();
    if (best.bytes().size() < 3)
        return {};
    return best;
}

}
