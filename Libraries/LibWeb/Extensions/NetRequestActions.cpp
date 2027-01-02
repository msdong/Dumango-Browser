/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/JsonParser.h>
#include <AK/StringBuilder.h>
#include <LibHTTP/Header.h>
#include <LibHTTP/HeaderList.h>
#include <LibURL/Parser.h>
#include <LibWeb/Extensions/NetRequestIndex.h>

namespace Web::Extensions::NetRequest {

static Optional<JsonObject> parse_object(StringView json)
{
    auto parsed = JsonValue::from_string(json);
    if (parsed.is_error() || !parsed.value().is_object())
        return {};
    return parsed.release_value().as_object();
}

static Optional<URL::URL> parse_redirect_url(StringView text)
{
    auto url = URL::Parser::basic_parse(text);
    if (!url.has_value() || url->scheme() == "javascript"sv || url->scheme() == "data"sv)
        return {};
    return url;
}

// https://developer.chrome.com/docs/extensions/reference/api/declarativeNetRequest#type-QueryTransform
static String transformed_query(StringView query, JsonObject const& transform)
{
    Vector<String> pairs;
    for (auto pair : query.split_view('&'))
        pairs.append(MUST(String::from_utf8(pair)));
    auto key_of = [](StringView pair) { return pair.substring_view(0, pair.find('=').value_or(pair.length())); };
    if (auto remove = transform.get_array("removeParams"sv); remove.has_value()) {
        pairs.remove_all_matching([&](String const& pair) {
            auto key = key_of(pair);
            return any_of(remove->values(), [&](JsonValue const& name) { return name.is_string() && name.as_string() == key; });
        });
    }
    if (auto params = transform.get_array("addOrReplaceParams"sv); params.has_value()) {
        for (auto const& param : params->values()) {
            if (!param.is_object())
                continue;
            auto key = param.as_object().get_string("key"sv);
            auto value = param.as_object().get_string("value"sv);
            if (!key.has_value() || !value.has_value())
                continue;
            auto replacement = MUST(String::formatted("{}={}", *key, *value));
            auto existing = pairs.find_first_index_if([&](String const& pair) { return key_of(pair) == key->bytes_as_string_view(); });
            if (existing.has_value())
                pairs[*existing] = replacement;
            else if (!param.as_object().get_bool("replaceOnly"sv).value_or(false))
                pairs.append(replacement);
        }
    }
    return MUST(String::join('&', pairs));
}

// https://developer.chrome.com/docs/extensions/reference/api/declarativeNetRequest#type-URLTransform
static Optional<URL::URL> transformed_url(URL::URL const& url, JsonObject const& transform)
{
    auto scheme = transform.get_string("scheme"sv).value_or(MUST(String::from_utf8(url.scheme())));
    if (!first_is_one_of(scheme.bytes_as_string_view(), "http"sv, "https"sv, "ws"sv, "wss"sv))
        return {};
    auto username = transform.get_string("username"sv).value_or(MUST(String::from_utf8(url.username())));
    auto password = transform.get_string("password"sv).value_or(MUST(String::from_utf8(url.password())));
    auto host = transform.get_string("host"sv).value_or(MUST(String::from_utf8(url.serialized_host())));
    Optional<String> port;
    if (auto given = transform.get_string("port"sv); given.has_value())
        port = given->is_empty() ? Optional<String> {} : Optional<String> { *given };
    else if (url.port().has_value())
        port = String::number(*url.port());
    auto path = transform.get_string("path"sv).value_or(MUST(String::from_utf8(url.serialize_path())));

    Optional<String> query;
    if (auto given = transform.get_string("query"sv); given.has_value())
        query = given->is_empty() ? Optional<String> {} : MUST(String::from_utf8(given->bytes_as_string_view().trim("?"sv, TrimMode::Left)));
    else if (url.query().has_value())
        query = MUST(String::from_utf8(*url.query()));
    if (auto query_transform = transform.get_object("queryTransform"sv); query_transform.has_value()) {
        auto result = transformed_query(query.has_value() ? query->bytes_as_string_view() : ""sv, *query_transform);
        query = result.is_empty() ? Optional<String> {} : Optional<String> { result };
    }
    Optional<String> fragment;
    if (auto given = transform.get_string("fragment"sv); given.has_value())
        fragment = given->is_empty() ? Optional<String> {} : MUST(String::from_utf8(given->bytes_as_string_view().trim("#"sv, TrimMode::Left)));
    else if (url.fragment().has_value())
        fragment = MUST(String::from_utf8(*url.fragment()));

    StringBuilder builder;
    builder.appendff("{}://", scheme);
    if (!username.is_empty() || !password.is_empty()) {
        builder.append(username);
        if (!password.is_empty())
            builder.appendff(":{}", password);
        builder.append('@');
    }
    builder.append(host);
    if (port.has_value())
        builder.appendff(":{}", *port);
    if (!path.starts_with('/'))
        builder.append('/');
    builder.append(path);
    if (query.has_value())
        builder.appendff("?{}", *query);
    if (fragment.has_value())
        builder.appendff("#{}", *fragment);
    return parse_redirect_url(builder.string_view());
}

static Optional<URL::URL> substituted_url(StringView substitution, Vector<String> const& captures)
{
    StringBuilder builder;
    for (size_t i = 0; i < substitution.length(); ++i) {
        auto c = substitution[i];
        if (c == '\\' && i + 1 < substitution.length()) {
            auto next = substitution[++i];
            if (next >= '0' && next <= '9') {
                auto group = static_cast<size_t>(next - '0');
                if (group < captures.size())
                    builder.append(captures[group]);
                continue;
            }
            builder.append(next);
            continue;
        }
        builder.append(c);
    }
    return parse_redirect_url(builder.string_view());
}

Optional<URL::URL> redirect_target(StringView action_json, URL::URL const& request_url, StringView extension_id, Optional<Vector<String>> const& regex_captures)
{
    auto action = parse_object(action_json);
    if (!action.has_value())
        return {};
    auto redirect = action->get_object("redirect"sv);
    if (!redirect.has_value())
        return {};
    if (auto url = redirect->get_string("url"sv); url.has_value())
        return parse_redirect_url(*url);
    if (auto path = redirect->get_string("extensionPath"sv); path.has_value())
        return URL::Parser::basic_parse(MUST(String::formatted("dumango-extension://{}{}", extension_id, *path)));
    if (auto transform = redirect->get_object("transform"sv); transform.has_value())
        return transformed_url(request_url, *transform);
    if (auto substitution = redirect->get_string("regexSubstitution"sv); substitution.has_value() && regex_captures.has_value())
        return substituted_url(*substitution, *regex_captures);
    return {};
}

Vector<HeaderOperation> header_operations(StringView action_json, bool request)
{
    Vector<HeaderOperation> operations;
    auto action = parse_object(action_json);
    if (!action.has_value())
        return operations;
    auto list = action->get_array(request ? "requestHeaders"sv : "responseHeaders"sv);
    if (!list.has_value())
        return operations;
    for (auto const& entry : list->values()) {
        if (!entry.is_object())
            continue;
        auto header = entry.as_object().get_string("header"sv);
        auto operation = entry.as_object().get_string("operation"sv);
        if (!header.has_value() || !operation.has_value())
            continue;
        HeaderOperation result { header->to_ascii_lowercase(), HeaderOperation::Kind::Set, {} };
        if (auto value = entry.as_object().get_string("value"sv); value.has_value())
            result.value = *value;
        // NB: A line break in a value would start another header, or another request.
        if (!HTTP::is_header_name(result.header) || (result.value.has_value() && !HTTP::is_header_value(*result.value)))
            continue;
        if (*operation == "append"sv)
            result.kind = HeaderOperation::Kind::Append;
        else if (*operation == "remove"sv)
            result.kind = HeaderOperation::Kind::Remove;
        operations.append(move(result));
    }
    return operations;
}

// Header values are matched as Chrome does: ignoring case, with "*" for any run of characters and "?" for any one.
static bool value_matches(StringView pattern, StringView value)
{
    size_t p = 0;
    size_t v = 0;
    Optional<size_t> star;
    size_t star_value = 0;
    while (v < value.length()) {
        if (p < pattern.length() && (pattern[p] == '?' || to_ascii_lowercase(pattern[p]) == to_ascii_lowercase(value[v]))) {
            ++p;
            ++v;
        } else if (p < pattern.length() && pattern[p] == '*') {
            star = p++;
            star_value = v;
        } else if (star.has_value()) {
            p = *star + 1;
            v = ++star_value;
        } else {
            return false;
        }
    }
    while (p < pattern.length() && pattern[p] == '*')
        ++p;
    return p == pattern.length();
}

static bool header_info_matches(JsonObject const& info, HTTP::HeaderList const& headers)
{
    auto name = info.get_string("header"sv);
    if (!name.has_value())
        return false;
    Vector<StringView> values;
    for (auto const& header : headers) {
        if (header.name.equals_ignoring_ascii_case(*name))
            values.append(header.value.view());
    }
    if (values.is_empty())
        return false;
    auto any_value_matches = [&](StringView key) {
        auto patterns = info.get_array(key);
        if (!patterns.has_value())
            return Optional<bool> {};
        return Optional<bool> { any_of(values, [&](StringView value) {
            return any_of(patterns->values(), [&](JsonValue const& pattern) { return pattern.is_string() && value_matches(pattern.as_string(), value); });
        }) };
    };
    if (auto matches = any_value_matches("values"sv); matches.has_value() && !*matches)
        return false;
    if (auto excluded = any_value_matches("excludedValues"sv); excluded.has_value() && *excluded)
        return false;
    return true;
}

bool response_headers_match(StringView condition_json, HTTP::HeaderList const& headers)
{
    auto condition = parse_object(condition_json);
    if (!condition.has_value())
        return false;
    auto list_matches = [&](StringView key) {
        auto list = condition->get_array(key);
        if (!list.has_value())
            return Optional<bool> {};
        return Optional<bool> { any_of(list->values(), [&](JsonValue const& info) { return info.is_object() && header_info_matches(info.as_object(), headers); }) };
    };
    if (auto matches = list_matches("responseHeaders"sv); matches.has_value() && !*matches)
        return false;
    if (auto excluded = list_matches("excludedResponseHeaders"sv); excluded.has_value() && *excluded)
        return false;
    return true;
}

}
