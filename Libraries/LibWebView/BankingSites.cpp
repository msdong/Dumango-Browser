/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonObject.h>
#include <LibCore/File.h>
#include <LibCore/Resource.h>
#include <LibCore/System.h>
#include <LibURL/Parser.h>
#include <LibWebView/BankingSites.h>
#include <LibWebView/SearchEngine.h>
#include <LibWebView/Settings.h>

namespace WebView {

static StringView without_www(StringView host)
{
    return host.starts_with("www."sv, CaseSensitivity::CaseInsensitive) ? host.substring_view(4) : host;
}

bool is_search_engine_page(URL::URL const& url, ReadonlySpan<SearchEngine> more_engines)
{
    if (!url.scheme().is_one_of("http"sv, "https"sv) || !url.host().has_value())
        return false;
    auto host = url.serialized_host();
    auto is_engine = [&](SearchEngine const& engine) {
        auto engine_url = URL::Parser::basic_parse(engine.query_url);
        if (!engine_url.has_value() || !engine_url->host().has_value())
            return false;
        return without_www(engine_url->serialized_host()).equals_ignoring_ascii_case(without_www(host));
    };
    return any_of(builtin_search_engines(), is_engine) || any_of(more_engines, is_engine);
}

bool is_search_engine_site_entry(StringView site)
{
    auto url = site.starts_with("https://"sv) || site.starts_with("http://"sv)
        ? URL::Parser::basic_parse(site)
        : URL::Parser::basic_parse(ByteString::formatted("https://{}/", site));
    return url.has_value() && is_search_engine_page(*url);
}

bool url_belongs_to_banking_sites(URL::URL const& url, ReadonlySpan<String> sites)
{
    if (!url.scheme().is_one_of("http"sv, "https"sv) || !url.host().has_value())
        return false;
    // NB: A search engine's pages are never a bank's, whatever the search was for or which list names their domain.
    if (is_search_engine_page(url))
        return false;
    auto host = url.serialized_host();
    auto domain = url.host()->registrable_domain();
    for (auto const& site : sites) {
        if (site.starts_with_bytes("https://"sv) || site.starts_with_bytes("http://"sv)) {
            if (auto site_url = URL::Parser::basic_parse(site); site_url.has_value() && site_url->serialized_host() == host)
                return true;
        } else if (domain.has_value() && site.equals_ignoring_ascii_case(*domain)) {
            return true;
        }
    }
    return false;
}

Vector<String> parse_banking_sites(JsonValue const& json)
{
    Vector<String> sites;
    if (!json.is_object())
        return sites;
    if (auto list = json.as_object().get_array("sites"sv); list.has_value()) {
        list->for_each([&](JsonValue const& site) {
            if (site.is_string() && !site.as_string().is_empty())
                sites.append(site.as_string());
        });
    }
    return sites;
}

Vector<String> parse_banking_site_patterns(JsonValue const& json)
{
    Vector<String> patterns;
    if (!json.is_object())
        return patterns;
    if (auto list = json.as_object().get_array("patterns"sv); list.has_value()) {
        list->for_each([&](JsonValue const& pattern) {
            // NB: A pattern needs a fixed part beside its wildcard and a top-level domain, so that none matches everything.
            if (pattern.is_string() && pattern.as_string().bytes().size() >= 6 && pattern.as_string().contains('.') && !pattern.as_string().starts_with_bytes("*."sv))
                patterns.append(pattern.as_string());
        });
    }
    return patterns;
}

bool url_matches_banking_site_patterns(URL::URL const& url, ReadonlySpan<String> patterns)
{
    if (!url.scheme().is_one_of("http"sv, "https"sv) || !url.host().has_value())
        return false;
    if (is_search_engine_page(url))
        return false;
    auto domain = url.host()->registrable_domain();
    if (!domain.has_value())
        return false;
    return any_of(patterns, [&](auto const& pattern) { return domain->bytes_as_string_view().matches(pattern, CaseSensitivity::CaseInsensitive); });
}

static JsonValue const& bundled_banking_sites_json()
{
    static auto const json = [] {
        auto resource = Core::Resource::load_from_uri("resource://ladybird/BankingSites.json"sv);
        if (resource.is_error())
            return JsonValue {};
        auto parsed = JsonValue::from_string(resource.value()->data());
        return parsed.is_error() ? JsonValue {} : parsed.release_value();
    }();
    return json;
}

Vector<String> const& known_banking_site_patterns()
{
    static auto const patterns = parse_banking_site_patterns(bundled_banking_sites_json());
    return patterns;
}

Vector<String> const& known_banking_sites()
{
    static auto const sites = parse_banking_sites(bundled_banking_sites_json());
    return sites;
}

// NB: The banks the user saved belong to the banking profile, so a normal window reads them from its settings file,
//     again only once it changed.
static Vector<String> const& banking_profile_sites(ByteString const& path)
{
    static Vector<String> sites;
    static Optional<i64> modified;
    auto stat = Core::System::stat(path);
    if (stat.is_error()) {
        sites.clear();
        modified.clear();
        return sites;
    }
    auto modified_now = static_cast<i64>(stat.value().st_mtime);
    if (modified == modified_now)
        return sites;
    modified = modified_now;
    sites.clear();
    auto file = Core::File::open(path, Core::File::OpenMode::Read);
    if (file.is_error())
        return sites;
    auto contents = file.value()->read_until_eof();
    if (contents.is_error())
        return sites;
    auto json = JsonValue::from_string(contents.value());
    if (json.is_error() || !json.value().is_object())
        return sites;
    if (auto list = json.value().as_object().get_array("bankingSites"sv); list.has_value()) {
        list->for_each([&](JsonValue const& site) {
            // NB: Earlier versions saved every site the user opened from the banking window's address bar, a search
            //     engine too, which is no bank.
            if (site.is_string() && !is_search_engine_site_entry(site.as_string()))
                sites.append(site.as_string());
        });
    }
    return sites;
}

bool suggests_banking_window_for(URL::URL const& url, Settings const& settings, Optional<ByteString> const& banking_settings_path)
{
    if (!settings.banking_window_hint())
        return false;
    if (!url.scheme().is_one_of("http"sv, "https"sv) || !url.host().has_value())
        return false;
    if (auto domain = url.host()->registrable_domain(); domain.has_value() && settings.banking_window_hint_dismissed().contains_slow(*domain))
        return false;
    if (is_search_engine_page(url, settings.custom_search_engines()))
        return false;
    return is_known_banking_site(url, banking_settings_path) || url_matches_banking_site_patterns(url, known_banking_site_patterns());
}

bool is_known_banking_site(URL::URL const& url, Optional<ByteString> const& banking_settings_path)
{
    if (url_belongs_to_banking_sites(url, known_banking_sites()))
        return true;
    return banking_settings_path.has_value() && url_belongs_to_banking_sites(url, banking_profile_sites(*banking_settings_path));
}

}
