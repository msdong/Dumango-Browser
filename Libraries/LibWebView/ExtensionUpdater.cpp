/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/AllOf.h>
#include <LibCore/Timer.h>
#include <LibWebView/Application.h>
#include <LibWebView/ExtensionHost.h>
#include <LibWebView/ExtensionUpdater.h>
#include <LibWebView/ExtensionWebStore.h>
#include <LibWebView/Extensions.h>

namespace WebView {

static constexpr auto first_check_delay = AK::Duration::from_seconds(5 * 60);
static constexpr auto check_interval = AK::Duration::from_seconds(5 * 60 * 60);

static Vector<String> sites_of(ExtensionManifest const& manifest)
{
    Vector<String> sites = manifest.host_permissions;
    for (auto const& script : manifest.content_scripts) {
        for (auto const& pattern : script.matches) {
            if (!sites.contains_slow(pattern))
                sites.append(pattern);
        }
    }
    return sites;
}

bool extension_update_keeps_access(ExtensionManifest const& installed, ExtensionManifest const& update)
{
    auto installed_sites = sites_of(installed);
    auto has_all_sites = installed_sites.contains_slow("<all_urls>"_string);
    auto new_sites = sites_of(update);
    auto sites_kept = all_of(new_sites, [&](auto const& site) { return has_all_sites || installed_sites.contains_slow(site); });
    auto permissions_kept = all_of(update.permissions, [&](auto const& permission) { return installed.permissions.contains_slow(permission); });
    return sites_kept && permissions_kept;
}

ExtensionUpdater& ExtensionUpdater::the()
{
    // NB: The updater lives as long as the process; its timer must not outlive the event loop at exit.
    static auto* updater = new ExtensionUpdater;
    return *updater;
}

void ExtensionUpdater::start()
{
    if (m_timer)
        return;
    m_timer = Core::Timer::create_single_shot(first_check_delay, [this] {
        if (Application::settings().automatic_extension_updates_allowed())
            check_now();
        m_timer->restart(check_interval);
    });
    m_timer->start();
}

void ExtensionUpdater::check_now(Function<void(ErrorOr<size_t>)> on_complete)
{
    if (on_complete)
        m_waiting.append(move(on_complete));
    if (m_checking)
        return;
    if (!Application::has_extension_host() || Application::the().is_banking_profile()) {
        finish();
        return;
    }
    m_checking = true;
    m_updated = 0;
    m_first_error = {};
    m_queue.clear();
    for (auto const& extension : Application::extension_store().extensions()) {
        if (extension.from_web_store && !extension.unpacked_path.has_value())
            m_queue.append(extension.id);
    }
    check_next();
}

void ExtensionUpdater::check_next()
{
    if (m_queue.is_empty()) {
        finish();
        return;
    }
    auto id = m_queue.take_first();
    auto extension = Application::extension_store().find(id);
    if (!extension.has_value()) {
        check_next();
        return;
    }
    download_from_web_store(id, extension->manifest.version, [this, id](ErrorOr<Optional<WebStoreDownload>> result) {
        auto& store = Application::extension_store();
        auto fail = [&](StringView message) {
            if (!m_first_error.has_value())
                m_first_error = message;
        };
        if (result.is_error()) {
            fail(result.error().string_literal());
        } else if (!result.value().has_value()) {
            (void)store.set_pending_update(id, {});
        } else if (auto installed = store.find(id); installed.has_value()) {
            auto const& download = *result.value();
            auto package = ExtensionStore::read_package(download.crx);
            // NB: Only a file the store signed, for this very extension, may update it.
            if (package.is_error()) {
                fail(package.error().string_literal());
            } else if (package.value().id != id || !package.value().from_web_store) {
                fail("Die Datei aus dem Chrome Web Store gehört nicht zu dieser Erweiterung."sv);
            } else if (!extension_update_keeps_access(installed->manifest, package.value().manifest)) {
                (void)store.set_pending_update(id, package.value().manifest.version);
            } else if (auto installed_id = store.install(download.crx); installed_id.is_error()) {
                fail(installed_id.error().string_literal());
            } else {
                Application::extension_host().did_install_extension(installed_id.value());
                ++m_updated;
            }
        }
        check_next();
    });
}

void ExtensionUpdater::finish()
{
    m_checking = false;
    auto waiting = move(m_waiting);
    for (auto& callback : waiting) {
        if (m_first_error.has_value() && m_updated == 0)
            callback(Error::from_string_view(*m_first_error));
        else
            callback(m_updated);
    }
}

}
