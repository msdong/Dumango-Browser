/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/AllOf.h>
#include <AK/Hex.h>
#include <AK/StringBuilder.h>
#include <LibCrypto/Hash/Hash.h>
#include <LibURL/Parser.h>
#include <LibWebView/BrowserFetch.h>
#include <LibWebView/ExtensionWebStore.h>

namespace WebView {

// NB: The update service of the store answers for the Chrome version the browser presents itself as.
static constexpr auto product_version = "153.0.0.0"sv;
static constexpr size_t maximum_answer_size = 64 * KiB;
static constexpr size_t maximum_extension_size = 128 * MiB;

static bool is_extension_id(StringView text)
{
    return text.length() == 32 && all_of(text, [](char c) { return c >= 'a' && c <= 'p'; });
}

Optional<String> web_store_id_from_text(StringView text)
{
    text = text.trim_whitespace();
    if (is_extension_id(text))
        return MUST(String::from_utf8(text));
    auto url = URL::Parser::basic_parse(text);
    if (!url.has_value())
        return {};
    return web_store_id_of_page(*url);
}

Optional<String> web_store_id_of_page(URL::URL const& url)
{
    if (url.scheme() != "https"sv || !url.host().has_value())
        return {};
    auto host = url.serialized_host().to_byte_string();
    // https://chromewebstore.google.com/detail/<name>/<id>, and the old https://chrome.google.com/webstore/detail/...
    Vector<ByteString> segments;
    for (size_t i = 0; i < url.path_segment_count(); ++i)
        segments.append(url.path_segment_at_index(i));
    size_t detail = 0;
    if (host == "chromewebstore.google.com"sv)
        detail = 0;
    else if (host == "chrome.google.com"sv && !segments.is_empty() && segments[0] == "webstore"sv)
        detail = 1;
    else
        return {};
    if (segments.size() <= detail || segments[detail] != "detail"sv)
        return {};
    // NB: The name is optional; the id is the segment after it, or the one right after "detail".
    for (size_t i = detail + 1; i < segments.size() && i <= detail + 2; ++i) {
        if (is_extension_id(segments[i]))
            return MUST(String::from_byte_string(segments[i]));
    }
    return {};
}

String web_store_page_url(StringView id)
{
    return MUST(String::formatted("https://chromewebstore.google.com/detail/{}", id));
}

static Optional<Vector<u32, 4>> parse_version(StringView version)
{
    Vector<u32, 4> parts;
    auto pieces = version.split_view('.', SplitBehavior::KeepEmpty);
    if (pieces.is_empty() || pieces.size() > 4)
        return {};
    for (auto piece : pieces) {
        if (piece.is_empty() || piece.length() > 5 || !all_of(piece, is_ascii_digit))
            return {};
        auto number = piece.to_number<u32>();
        if (!number.has_value() || *number > 65535)
            return {};
        parts.append(*number);
    }
    while (parts.size() < 4)
        parts.append(0);
    return parts;
}

Optional<int> compare_extension_versions(StringView a, StringView b)
{
    auto first = parse_version(a);
    auto second = parse_version(b);
    if (!first.has_value() || !second.has_value())
        return {};
    for (size_t i = 0; i < 4; ++i) {
        if ((*first)[i] != (*second)[i])
            return (*first)[i] < (*second)[i] ? -1 : 1;
    }
    return 0;
}

URL::URL web_store_update_check_url(StringView id, Optional<StringView> installed_version)
{
    // NB: Only the id and the installed version leave the browser; the request carries no cookies.
    auto url = MUST(String::formatted("https://clients2.google.com/service/update2/crx?prodversion={}&acceptformat=crx3&x=id%3D{}%26v%3D{}%26uc",
        product_version, id, installed_version.value_or("0.0.0.0"sv)));
    return URL::Parser::basic_parse(url).release_value();
}

// The value of an attribute of an element's start tag, with XML's character references undone.
static Optional<String> attribute(StringView tag, StringView name)
{
    size_t start = 0;
    while (true) {
        auto found = tag.find(name, start);
        if (!found.has_value())
            return {};
        auto after = *found + name.length();
        bool starts_word = *found == 0 || is_ascii_space(tag[*found - 1]);
        if (starts_word && after + 1 < tag.length() && tag[after] == '=' && tag[after + 1] == '"') {
            auto value_start = after + 2;
            auto end = tag.find('"', value_start);
            if (!end.has_value())
                return {};
            auto raw = tag.substring_view(value_start, *end - value_start);
            StringBuilder builder;
            for (size_t i = 0; i < raw.length(); ++i) {
                if (raw[i] != '&') {
                    builder.append(raw[i]);
                    continue;
                }
                auto rest = raw.substring_view(i);
                if (rest.starts_with("&amp;"sv)) {
                    builder.append('&');
                    i += 4;
                } else if (rest.starts_with("&quot;"sv)) {
                    builder.append('"');
                    i += 5;
                } else if (rest.starts_with("&lt;"sv)) {
                    builder.append('<');
                    i += 3;
                } else if (rest.starts_with("&gt;"sv)) {
                    builder.append('>');
                    i += 3;
                } else if (rest.starts_with("&apos;"sv)) {
                    builder.append('\'');
                    i += 5;
                } else {
                    return {};
                }
            }
            auto value = builder.to_string();
            if (value.is_error())
                return {};
            return value.release_value();
        }
        start = after;
    }
}

// The start tag of the first element with the name, from where the search begins.
static Optional<StringView> start_tag(StringView xml, StringView name, size_t& position)
{
    auto needle = ByteString::formatted("<{}", name);
    while (true) {
        auto found = xml.find(needle, position);
        if (!found.has_value())
            return {};
        auto after = *found + needle.length();
        if (after < xml.length() && (is_ascii_space(xml[after]) || xml[after] == '>' || xml[after] == '/')) {
            auto end = xml.find('>', after);
            if (!end.has_value())
                return {};
            position = *end + 1;
            return xml.substring_view(*found, *end + 1 - *found);
        }
        position = after;
    }
}

ErrorOr<Optional<WebStoreUpdate>> parse_web_store_update_response(StringView xml, StringView id)
{
    size_t position = 0;
    if (!start_tag(xml, "gupdate"sv, position).has_value())
        return Error::from_string_literal("Der Chrome Web Store hat keine verständliche Antwort gegeben.");
    for (auto app = start_tag(xml, "app"sv, position); app.has_value(); app = start_tag(xml, "app"sv, position)) {
        if (attribute(*app, "appid"sv).value_or({}) != id)
            continue;
        if (attribute(*app, "status"sv).value_or({}) != "ok"sv)
            return Error::from_string_literal("Der Chrome Web Store kennt diese Erweiterung nicht.");
        auto check = start_tag(xml, "updatecheck"sv, position);
        if (!check.has_value())
            return Error::from_string_literal("Der Chrome Web Store hat keine verständliche Antwort gegeben.");
        auto status = attribute(*check, "status"sv).value_or({});
        if (status == "noupdate"sv)
            return Optional<WebStoreUpdate> {};
        if (status != "ok"sv)
            return Error::from_string_literal("Der Chrome Web Store bietet diese Erweiterung nicht an.");
        auto version = attribute(*check, "version"sv);
        auto codebase = attribute(*check, "codebase"sv);
        auto hash = attribute(*check, "hash_sha256"sv);
        auto size = attribute(*check, "size"sv);
        if (!version.has_value() || !compare_extension_versions(*version, *version).has_value() || !codebase.has_value() || !hash.has_value() || hash->bytes().size() != 64 || !size.has_value())
            return Error::from_string_literal("Der Chrome Web Store hat keine verständliche Antwort gegeben.");
        auto url = URL::Parser::basic_parse(*codebase);
        auto bytes = size->to_number<u64>();
        if (!url.has_value() || url->scheme() != "https"sv || !bytes.has_value() || *bytes == 0 || *bytes > maximum_extension_size)
            return Error::from_string_literal("Der Chrome Web Store hat keine verständliche Antwort gegeben.");
        auto sha256 = decode_hex(hash->bytes_as_string_view());
        if (sha256.is_error())
            return Error::from_string_literal("Der Chrome Web Store hat keine verständliche Antwort gegeben.");
        return WebStoreUpdate { .version = version.release_value(), .codebase = url.release_value(), .sha256 = sha256.release_value(), .size = *bytes };
    }
    return Error::from_string_literal("Der Chrome Web Store kennt diese Erweiterung nicht.");
}

void download_from_web_store(String id, Optional<String> installed_version, Function<void(ErrorOr<Optional<WebStoreDownload>>)> on_complete)
{
    auto check_url = web_store_update_check_url(id, installed_version.map([](auto const& version) { return version.bytes_as_string_view(); }));
    fetch_for_browser(check_url, maximum_answer_size, [id, installed_version, on_complete = move(on_complete)](Optional<ByteBuffer> answer) mutable {
        if (!answer.has_value())
            return on_complete(Error::from_string_literal("Der Chrome Web Store ist nicht erreichbar."));
        auto update = parse_web_store_update_response(StringView { answer->bytes() }, id);
        if (update.is_error())
            return on_complete(update.release_error());
        if (!update.value().has_value())
            return on_complete(Optional<WebStoreDownload> {});
        auto offered = update.release_value().release_value();
        if (installed_version.has_value() && compare_extension_versions(offered.version, *installed_version).value_or(0) <= 0)
            return on_complete(Optional<WebStoreDownload> {});
        auto codebase = offered.codebase;
        fetch_for_browser(codebase, maximum_extension_size, [offered = move(offered), on_complete = move(on_complete)](Optional<ByteBuffer> file) mutable {
            if (!file.has_value())
                return on_complete(Error::from_string_literal("Die Erweiterung konnte nicht aus dem Chrome Web Store geladen werden."));
            auto digest = Crypto::Hash::digest(Crypto::Hash::HashKind::SHA256, file->bytes());
            if (file->size() != offered.size || digest.bytes() != offered.sha256.bytes())
                return on_complete(Error::from_string_literal("Die Datei aus dem Chrome Web Store ist nicht die angekündigte."));
            return on_complete(Optional<WebStoreDownload> { WebStoreDownload { .version = move(offered.version), .crx = file.release_value() } });
        },
            {}, AK::Duration::from_seconds(300));
    });
}

}
