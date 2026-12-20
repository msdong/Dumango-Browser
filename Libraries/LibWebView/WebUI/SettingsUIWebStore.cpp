/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibWebView/Application.h>
#include <LibWebView/ExtensionUpdater.h>
#include <LibWebView/ExtensionWebStore.h>
#include <LibWebView/Extensions.h>
#include <LibWebView/WebUI/SettingsUI.h>

namespace WebView {

static String error_message(Error const& error, StringView fallback)
{
    auto literal = error.string_literal();
    return MUST(String::from_utf8(literal.is_empty() ? fallback : literal));
}

// Downloads an extension from the Chrome Web Store by its link or id and shows what it may do; the user's yes installs
// the very file that was checked.
void SettingsUI::inspect_web_store_extension(JsonValue const& data)
{
    auto fail = [this](StringView message) {
        JsonObject result;
        result.set("error"sv, MUST(String::from_utf8(message)));
        async_send_message("extensionInspected"sv, move(result));
    };
    if (Application::the().is_banking_profile())
        return fail("Im Banking-Fenster laufen keine Erweiterungen."sv);
    auto id = data.is_string() ? web_store_id_from_text(data.as_string()) : Optional<String> {};
    if (!id.has_value())
        return fail("Das ist kein Link zu einer Erweiterung im Chrome Web Store."sv);
    m_web_store_download = {};
    download_from_web_store(*id, {}, [self = NonnullRefPtr { *this }, id = *id](ErrorOr<Optional<WebStoreDownload>> result) {
        auto fail = [&](String message) {
            JsonObject object;
            object.set("error"sv, move(message));
            self->async_send_message("extensionInspected"sv, move(object));
        };
        if (result.is_error())
            return fail(error_message(result.error(), "Die Erweiterung konnte nicht aus dem Chrome Web Store geladen werden."sv));
        if (!result.value().has_value())
            return fail("Der Chrome Web Store bietet diese Erweiterung nicht an."_string);
        self->m_web_store_download = SettingsUI::PendingWebStoreFile { .id = id, .crx = move(result.value()->crx) };
        self->install_extension_archive(self->m_web_store_download->crx, InstallStep::Inspect, false, id);
    });
}

void SettingsUI::install_web_store_extension(JsonValue const& data)
{
    if (!data.is_object() || !m_web_store_download.has_value())
        return;
    auto id = data.as_object().get_string("id"sv);
    if (id != m_web_store_download->id)
        return;
    auto download = m_web_store_download.release_value();
    install_extension_archive(download.crx, InstallStep::Install, data.as_object().get_bool("replace"sv).value_or(false), download.id);
}

void SettingsUI::check_extension_updates()
{
    ExtensionUpdater::the().check_now([self = NonnullRefPtr { *this }](ErrorOr<size_t> result) {
        JsonObject object;
        if (result.is_error())
            object.set("error"sv, error_message(result.error(), "Die Erweiterungen konnten nicht aktualisiert werden."sv));
        else
            object.set("updated"sv, result.value());
        self->async_send_message("extensionUpdatesChecked"sv, move(object));
        self->load_extensions();
    });
}

}
