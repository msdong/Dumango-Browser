/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonObject.h>
#include <LibURL/Parser.h>
#include <LibWebView/Application.h>
#include <LibWebView/ViewImplementation.h>
#include <LibWebView/WebContentClient.h>
#include <LibWebView/WebContentPage.h>
#include <LibWebView/WebUI/HttpsOnlyUI.h>

namespace WebView {

void HttpsOnlyUI::register_interfaces()
{
    register_interface("loadHttpsOnlyWarning"sv, [this](auto const&) {
        load_https_only_warning();
    });
    register_interface("loadOverHttp"sv, [this](auto const& data) {
        answer_https_only_warning(data, true);
    });
    register_interface("goBack"sv, [this](auto const& data) {
        answer_https_only_warning(data, false);
    });
}

ViewImplementation* HttpsOnlyUI::view() const
{
    if (!has_client())
        return nullptr;

    auto* page = client().page(page_id());
    if (!page || !page->displays_tab())
        return nullptr;
    return &page->view();
}

void HttpsOnlyUI::load_https_only_warning()
{
    auto* view = this->view();
    if (!view || !view->https_only_warning().has_value()) {
        async_send_message("loadHttpsOnlyWarning"sv, JsonValue {});
        return;
    }

    auto const& warning = *view->https_only_warning();

    JsonObject object;
    // The URL identifies the answer. The page shows the host only, which leaves out credentials, paths and queries.
    object.set("url"sv, warning.https_url.serialize());
    object.set("host"sv, MUST(String::from_utf8(warning.http_url.serialized_host())));
    // The banking window never loads a page unencrypted, so it does not offer to.
    object.set("banking"sv, Application::the().is_banking_profile());
    object.set("tlsProblem"sv, warning.tls_problem);
    async_send_message("loadHttpsOnlyWarning"sv, move(object));
}

void HttpsOnlyUI::answer_https_only_warning(JsonValue const& data, bool load_over_http)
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
        view->answer_https_only_warning({}, *url, load_over_http);
}

}
