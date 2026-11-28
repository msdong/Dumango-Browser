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
#include <LibWebView/Settings.h>

namespace WebView {

bool url_belongs_to_banking_sites(URL::URL const& url, ReadonlySpan<String> sites)
{
    if (!url.scheme().is_one_of("http"sv, "https"sv) || !url.host().has_value())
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

Vector<String> const& known_banking_sites()
{
    static auto const sites = [] {
        auto resource = Core::Resource::load_from_uri("resource://ladybird/BankingSites.json"sv);
        if (resource.is_error())
            return Vector<String> {};
        auto json = JsonValue::from_string(resource.value()->data());
        if (json.is_error())
            return Vector<String> {};
        return parse_banking_sites(json.value());
    }();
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
            if (site.is_string())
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
    if (url_belongs_to_banking_sites(url, known_banking_sites()))
        return true;
    if (banking_settings_path.has_value())
        return url_belongs_to_banking_sites(url, banking_profile_sites(*banking_settings_path));
    return false;
}

}
