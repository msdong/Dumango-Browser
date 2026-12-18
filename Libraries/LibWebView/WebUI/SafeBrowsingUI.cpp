/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonObject.h>
#include <LibURL/Parser.h>
#include <LibWebView/Application.h>
#include <LibWebView/ViewImplementation.h>
#include <LibWebView/WebContentClient.h>
#include <LibWebView/WebContentPage.h>
#include <LibWebView/WebUI/SafeBrowsingUI.h>

namespace WebView {

void SafeBrowsingUI::register_interfaces()
{
    register_interface("loadSafeBrowsingWarning"sv, [this](auto const&) {
        load_safe_browsing_warning();
    });
    register_interface("goBack"sv, [this](auto const& data) {
        answer_safe_browsing_warning(data, false);
    });
    register_interface("openAnyway"sv, [this](auto const& data) {
        answer_safe_browsing_warning(data, true);
    });
    register_interface("checkAgain"sv, [this](auto const& data) {
        if (!data.is_object())
            return;
        auto url = data.as_object().get_string("url"sv).map([](auto const& string) { return URL::Parser::basic_parse(string); });
        if (auto* view = this->view(); view && url.has_value() && url->has_value())
            view->check_safe_browsing_warning_again({}, **url);
    });
}

ViewImplementation* SafeBrowsingUI::view() const
{
    if (!has_client())
        return nullptr;

    auto* page = client().page(page_id());
    if (!page || !page->displays_tab())
        return nullptr;
    return &page->view();
}

static StringView threat_name(SafeBrowsingThreat threat)
{
    switch (threat) {
    case SafeBrowsingThreat::Phishing:
        return "phishing"sv;
    case SafeBrowsingThreat::Malware:
        return "malware"sv;
    case SafeBrowsingThreat::ReportedByUser:
        return "reported"sv;
    case SafeBrowsingThreat::Dangerous:
        return "dangerous"sv;
    case SafeBrowsingThreat::Unverified:
        return "unverified"sv;
    }
    VERIFY_NOT_REACHED();
}

void SafeBrowsingUI::load_safe_browsing_warning()
{
    auto* view = this->view();
    if (!view || !view->safe_browsing_warning().has_value()) {
        async_send_message("loadSafeBrowsingWarning"sv, JsonValue {});
        return;
    }

    auto const& warning = *view->safe_browsing_warning();
    JsonObject object;
    // The URL identifies the answer; the page shows it in full in its details, as the user may want to compare it.
    object.set("url"sv, warning.url.serialize());
    object.set("host"sv, MUST(String::from_utf8(warning.url.serialized_host())));
    object.set("threat"sv, threat_name(warning.match.threat));
    object.set("banking"sv, Application::the().is_banking_profile());
    if (warning.match.feed_name.has_value())
        object.set("source"sv, MUST(String::from_utf8(*warning.match.feed_name)));
    object.set("online"sv, warning.match.online);
    async_send_message("loadSafeBrowsingWarning"sv, move(object));
}

void SafeBrowsingUI::answer_safe_browsing_warning(JsonValue const& data, bool open_anyway)
{
    if (!data.is_object())
        return;
    auto url_string = data.as_object().get_string("url"sv);
    if (!url_string.has_value())
        return;
    auto url = URL::Parser::basic_parse(*url_string);
    if (!url.has_value())
        return;

    if (auto* view = this->view())
        view->answer_safe_browsing_warning({}, *url, open_anyway);
}

}
