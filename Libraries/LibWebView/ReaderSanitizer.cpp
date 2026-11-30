/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/CharacterTypes.h>
#include <AK/StringBuilder.h>
#include <LibURL/Parser.h>
#include <LibWebView/ReaderSanitizer.h>

namespace WebView {

static constexpr Array allowed_elements {
    "p"sv, "pre"sv, "br"sv, "hr"sv, "h2"sv, "h3"sv, "h4"sv, "h5"sv, "h6"sv, "ul"sv, "ol"sv, "li"sv, "blockquote"sv,
    "figure"sv, "figcaption"sv, "em"sv, "strong"sv, "b"sv, "i"sv, "sub"sv, "sup"sv, "code"sv, "mark"sv, "q"sv, "cite"sv,
    "small"sv, "s"sv, "del"sv, "ins"sv, "abbr"sv, "dl"sv, "dt"sv, "dd"sv, "table"sv, "thead"sv, "tbody"sv, "tfoot"sv,
    "tr"sv, "td"sv, "th"sv, "caption"sv, "a"sv, "img"sv
};

// Elements whose content is no text to read, which goes with them.
static constexpr Array elements_dropped_with_content {
    "script"sv, "style"sv, "template"sv, "noscript"sv, "noembed"sv, "noframes"sv, "iframe"sv, "object"sv, "embed"sv,
    "textarea"sv, "title"sv, "xmp"sv, "svg"sv, "math"sv, "select"sv, "plaintext"sv
};

static bool is_void_element(StringView name)
{
    return name.is_one_of("br"sv, "hr"sv, "img"sv);
}

static ByteString decode_character_references(StringView value)
{
    StringBuilder builder;
    for (size_t i = 0; i < value.length(); ++i) {
        if (value[i] != '&') {
            builder.append(value[i]);
            continue;
        }
        auto end = value.find(';', i);
        if (!end.has_value() || *end - i > 10) {
            builder.append('&');
            continue;
        }
        auto reference = value.substring_view(i + 1, *end - i - 1);
        Optional<u32> code_point;
        if (reference == "amp"sv)
            code_point = '&';
        else if (reference == "quot"sv)
            code_point = '"';
        else if (reference == "apos"sv)
            code_point = '\'';
        else if (reference == "lt"sv)
            code_point = '<';
        else if (reference == "gt"sv)
            code_point = '>';
        else if (reference.starts_with("#x"sv, CaseSensitivity::CaseInsensitive))
            code_point = reference.substring_view(2).to_number<u32>(TrimWhitespace::No, 16);
        else if (reference.starts_with('#'))
            code_point = reference.substring_view(1).to_number<u32>();
        if (!code_point.has_value() || *code_point == 0 || *code_point > 0x10FFFF || (*code_point >= 0xD800 && *code_point <= 0xDFFF)) {
            builder.append('&');
            continue;
        }
        builder.append_code_point(*code_point);
        i = *end;
    }
    return builder.to_byte_string();
}

static void append_escaped_attribute(StringBuilder& builder, StringView value)
{
    for (auto c : value) {
        switch (c) {
        case '&':
            builder.append("&amp;"sv);
            break;
        case '"':
            builder.append("&quot;"sv);
            break;
        case '<':
            builder.append("&lt;"sv);
            break;
        case '>':
            builder.append("&gt;"sv);
            break;
        default:
            builder.append(c);
        }
    }
}

static Optional<ByteString> allowed_url(StringView value, bool for_image)
{
    auto url = URL::Parser::basic_parse(decode_character_references(value.trim_whitespace()));
    if (!url.has_value())
        return {};
    if (for_image ? !url->scheme().is_one_of("http"sv, "https"sv) : !url->scheme().is_one_of("http"sv, "https"sv, "mailto"sv))
        return {};
    return url->serialize().to_byte_string();
}

struct Tag {
    ByteString name;
    bool is_end { false };
    Optional<ByteString> href;
    Optional<ByteString> src;
    Optional<ByteString> alt;
};

// Reads the tag that starts at `position`, which holds a '<', and moves past it. Gives nothing for a '<' that starts
// no tag, as in "a < b".
static Optional<Tag> read_tag(StringView html, size_t& position)
{
    auto start = position + 1;
    if (start >= html.length())
        return {};
    Tag tag;
    auto index = start;
    if (html[index] == '/') {
        tag.is_end = true;
        ++index;
    }
    if (index >= html.length() || !is_ascii_alpha(html[index]))
        return {};
    auto name_start = index;
    while (index < html.length() && is_ascii_alphanumeric(html[index]))
        ++index;
    tag.name = html.substring_view(name_start, index - name_start).to_ascii_lowercase_string().to_byte_string();

    while (index < html.length() && html[index] != '>') {
        if (is_ascii_space(html[index]) || html[index] == '/') {
            ++index;
            continue;
        }
        auto attribute_start = index;
        while (index < html.length() && !is_ascii_space(html[index]) && !first_is_one_of(html[index], '=', '>', '/'))
            ++index;
        auto attribute_name = html.substring_view(attribute_start, index - attribute_start).to_ascii_lowercase_string();
        while (index < html.length() && is_ascii_space(html[index]))
            ++index;
        StringView value;
        if (index < html.length() && html[index] == '=') {
            ++index;
            while (index < html.length() && is_ascii_space(html[index]))
                ++index;
            if (index < html.length() && (html[index] == '"' || html[index] == '\'')) {
                auto quote = html[index++];
                auto value_start = index;
                while (index < html.length() && html[index] != quote)
                    ++index;
                value = html.substring_view(value_start, index - value_start);
                if (index < html.length())
                    ++index;
            } else {
                auto value_start = index;
                while (index < html.length() && !is_ascii_space(html[index]) && html[index] != '>')
                    ++index;
                value = html.substring_view(value_start, index - value_start);
            }
        }
        if (tag.is_end)
            continue;
        if (tag.name == "a"sv && attribute_name == "href"sv)
            tag.href = allowed_url(value, false);
        else if (tag.name == "img"sv && attribute_name == "src"sv)
            tag.src = allowed_url(value, true);
        else if (tag.name == "img"sv && attribute_name == "alt"sv)
            tag.alt = decode_character_references(value);
    }
    position = index < html.length() ? index + 1 : html.length();
    return tag;
}

String sanitize_reader_html(StringView html)
{
    StringBuilder builder;
    size_t position = 0;
    while (position < html.length()) {
        auto c = html[position];
        if (c != '<') {
            if (c == '>')
                builder.append("&gt;"sv);
            else
                builder.append(c);
            ++position;
            continue;
        }

        if (html.substring_view(position).starts_with("<!--"sv)) {
            auto end = html.find("-->"sv, position + 4);
            position = end.has_value() ? *end + 3 : html.length();
            continue;
        }
        // A declaration or processing instruction, which an article has no use for.
        if (position + 1 < html.length() && (html[position + 1] == '!' || html[position + 1] == '?')) {
            auto end = html.find('>', position);
            position = end.has_value() ? *end + 1 : html.length();
            continue;
        }

        auto tag_start = position;
        auto tag = read_tag(html, position);
        if (!tag.has_value()) {
            builder.append("&lt;"sv);
            position = tag_start + 1;
            continue;
        }

        if (!tag->is_end && any_of(elements_dropped_with_content, [&](auto name) { return name == tag->name; })) {
            // NB: The content runs up to the element's end tag, whatever it holds.
            auto end_tag = ByteString::formatted("</{}", tag->name);
            auto end = html.find(end_tag, position);
            while (end.has_value() && *end + end_tag.length() < html.length() && is_ascii_alphanumeric(html[*end + end_tag.length()]))
                end = html.find(end_tag, *end + 1);
            if (!end.has_value()) {
                position = html.length();
                continue;
            }
            auto close = html.find('>', *end);
            position = close.has_value() ? *close + 1 : html.length();
            continue;
        }

        if (!any_of(allowed_elements, [&](auto name) { return name == tag->name; }))
            continue;

        if (tag->is_end) {
            if (!is_void_element(tag->name))
                builder.appendff("</{}>", tag->name);
            continue;
        }

        if (tag->name == "img"sv) {
            if (!tag->src.has_value())
                continue;
            builder.append("<img src=\""sv);
            append_escaped_attribute(builder, *tag->src);
            builder.append("\" alt=\""sv);
            append_escaped_attribute(builder, tag->alt.value_or({}));
            builder.append("\" loading=\"lazy\">"sv);
            continue;
        }
        if (tag->name == "a"sv) {
            if (tag->href.has_value()) {
                builder.append("<a href=\""sv);
                append_escaped_attribute(builder, *tag->href);
                builder.append("\">"sv);
            } else {
                builder.append("<a>"sv);
            }
            continue;
        }
        builder.appendff("<{}>", tag->name);
    }
    return builder.to_string_without_validation();
}

}
