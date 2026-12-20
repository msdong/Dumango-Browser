/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/AllOf.h>
#include <AK/Base64.h>
#include <AK/JsonArray.h>
#include <LibWebView/Application.h>
#include <LibWebView/ExtensionHost.h>
#include <LibWebView/Extensions.h>
#include <LibWebView/WebUI/SettingsUI.h>

namespace WebView {

void SettingsUI::register_extension_interfaces()
{
    register_interface("loadExtensions"sv, [this](auto const&) {
        load_extensions();
    });
    register_interface("inspectExtension"sv, [this](auto const& data) {
        install_extension(data, InstallStep::Inspect);
    });
    register_interface("installExtension"sv, [this](auto const& data) {
        install_extension(data, InstallStep::Install);
    });
    register_interface("loadUnpackedExtension"sv, [this](auto const&) {
        load_unpacked_extension();
    });
    register_interface("reloadExtension"sv, [this](auto const& data) {
        reload_unpacked_extension(data);
    });
    register_interface("setExtensionEnabled"sv, [this](auto const& data) {
        if (!data.is_object())
            return;
        auto id = data.as_object().get_string("id"sv);
        auto enabled = data.as_object().get_bool("enabled"sv);
        if (id.has_value() && enabled.has_value())
            (void)Application::extension_store().set_enabled(*id, *enabled);
        load_extensions();
    });
    register_interface("setExtensionPinned"sv, [this](auto const& data) {
        if (!data.is_object())
            return;
        auto id = data.as_object().get_string("id"sv);
        auto pinned = data.as_object().get_bool("pinned"sv);
        if (id.has_value() && pinned.has_value())
            (void)Application::extension_store().set_pinned(*id, *pinned);
        load_extensions();
    });
    register_interface("uninstallExtension"sv, [this](auto const& data) {
        if (data.is_string() && !Application::extension_store().uninstall(data.as_string()).is_error())
            Application::extension_host().forget_extension(data.as_string());
        load_extensions();
    });
    register_interface("inspectWebStoreExtension"sv, [this](auto const& data) {
        inspect_web_store_extension(data);
    });
    register_interface("installWebStoreExtension"sv, [this](auto const& data) {
        install_web_store_extension(data);
    });
    register_interface("checkExtensionUpdates"sv, [this](auto const&) {
        check_extension_updates();
    });
    register_interface("revokeExtensionGrants"sv, [this](auto const& data) {
        if (data.is_string())
            Application::extension_host().revoke_all_grants(data.as_string());
        load_extensions();
    });
}

// What an extension may do, in words, for the list and for the question before it is installed.
static JsonArray describe_extension_access(ExtensionManifest const& manifest)
{
    JsonArray access;
    Vector<String> hosts = manifest.host_permissions;
    for (auto const& script : manifest.content_scripts) {
        for (auto const& pattern : script.matches) {
            if (!hosts.contains_slow(pattern))
                hosts.append(pattern);
        }
    }
    auto all_sites = any_of(hosts, [](auto const& pattern) {
        return pattern == "<all_urls>"sv || pattern.bytes_as_string_view().starts_with("*://*/"sv) || pattern.bytes_as_string_view().starts_with("https://*/"sv) || pattern.bytes_as_string_view().starts_with("http://*/"sv);
    });
    if (all_sites)
        access.must_append("Inhalte aller Websites lesen und ändern"_string);
    else if (!hosts.is_empty())
        access.must_append(MUST(String::formatted("Inhalte dieser Websites lesen und ändern: {}", MUST(String::join(", "sv, hosts)))));
    auto has = [&](StringView permission) { return manifest.permissions.contains_slow(MUST(String::from_utf8(permission))); };
    if (has("tabs"sv))
        access.must_append("Adressen und Titel deiner Tabs sehen"_string);
    if (has("storage"sv) || has("unlimitedStorage"sv))
        access.must_append("Eigene Daten im Profil speichern"_string);
    if (has("clipboardWrite"sv) || has("clipboardRead"sv))
        access.must_append("Die Zwischenablage nutzen"_string);
    if (has("notifications"sv))
        access.must_append("Benachrichtigungen zeigen"_string);
    if (has("declarativeNetRequest"sv) || has("declarativeNetRequestWithHostAccess"sv))
        access.must_append("Inhalte auf Seiten blockieren und Anfragen umleiten"_string);
    if (has("declarativeNetRequestFeedback"sv))
        access.must_append("Sehen, welche Anfragen sie blockiert hat"_string);
    return access;
}

static StringView describe_identity(InstalledExtension const& extension)
{
    if (extension.from_web_store)
        return "Aus dem Chrome Web Store"sv;
    switch (extension.identity) {
    case ExtensionIdentity::SignedCrx:
        return "Signiert"sv;
    case ExtensionIdentity::ManifestKey:
        return "Mit Schlüssel im Manifest, nicht signiert"sv;
    case ExtensionIdentity::Unpacked:
        return "Aus einem Ordner geladen"sv;
    case ExtensionIdentity::Legacy:
        return "Nicht signiert"sv;
    }
    VERIFY_NOT_REACHED();
}

static JsonObject describe_extension(String const& id, ExtensionManifest const& manifest)
{
    JsonObject object;
    object.set("id"sv, id);
    object.set("name"sv, manifest.name);
    object.set("version"sv, manifest.version);
    object.set("description"sv, manifest.description);
    object.set("manifestVersion"sv, manifest.manifest_version);
    object.set("access"sv, describe_extension_access(manifest));
    object.set("hasPopup"sv, manifest.action_popup.has_value());
    object.set("hasOptions"sv, manifest.options_page.has_value());
    return object;
}

void SettingsUI::load_extensions()
{
    auto& store = Application::extension_store();
    JsonArray extensions;
    for (auto const& extension : store.extensions()) {
        auto object = describe_extension(extension.id, extension.manifest);
        object.set("enabled"sv, extension.enabled);
        object.set("pinned"sv, extension.pinned);
        object.set("hasAction"sv, extension.manifest.has_action);
        object.set("identity"sv, describe_identity(extension));
        object.set("webStore"sv, extension.from_web_store);
        if (extension.pending_update_version.has_value())
            object.set("pendingUpdate"sv, *extension.pending_update_version);
        if (extension.unpacked_path.has_value())
            object.set("path"sv, MUST(String::from_byte_string(*extension.unpacked_path)));
        // NB: The icon goes to the page as a data URL, if it is a small image.
        if (extension.manifest.icon.has_value()) {
            auto path = extension.manifest.icon->bytes_as_string_view();
            auto type = path.ends_with(".png"sv, CaseSensitivity::CaseInsensitive) ? "image/png"sv : path.ends_with(".svg"sv, CaseSensitivity::CaseInsensitive) ? "image/svg+xml"sv : ""sv;
            if (!type.is_empty()) {
                if (auto bytes = store.read_file(extension.id, path); !bytes.is_error() && bytes.value().size() <= 256 * KiB) {
                    if (auto encoded = encode_base64(bytes.value()); !encoded.is_error())
                        object.set("icon"sv, MUST(String::formatted("data:{};base64,{}", type, encoded.value())));
                }
            }
        }
        // NB: What the user granted later, which they can take back here.
        JsonArray granted;
        if (!extension.granted_host_permissions.is_empty())
            granted.must_append(MUST(String::formatted("Inhalte dieser Websites lesen und ändern: {}", MUST(String::join(", "sv, extension.granted_host_permissions)))));
        for (auto const& permission : extension.granted_permissions)
            granted.must_append(MUST(String::formatted("Berechtigung „{}“", permission)));
        object.set("granted"sv, move(granted));
        extensions.must_append(move(object));
    }
    async_send_message("extensions"sv, move(extensions));
}

static String error_text(Error const& error, StringView fallback)
{
    // NB: The store's own refusals are written for the user; anything else gets the fallback.
    auto literal = error.string_literal();
    if (!literal.is_empty() && !all_of(literal, [](char c) { return static_cast<u8>(c) < 0x80; }))
        return MUST(String::from_utf8(literal));
    if (literal.starts_with("Die"sv) || literal.starts_with("Das"sv) || literal.starts_with("Es "sv) || literal.starts_with("Eine"sv) || literal.starts_with("Keine"sv) || literal.starts_with("Im "sv) || literal.starts_with("Der "sv))
        return MUST(String::from_utf8(literal));
    return MUST(String::from_utf8(fallback));
}

void SettingsUI::install_extension(JsonValue const& data, InstallStep step)
{
    JsonObject result;
    auto fail = [&](StringView message) {
        result.set("error"sv, MUST(String::from_utf8(message)));
        async_send_message(step == InstallStep::Inspect ? "extensionInspected"sv : "extensionInstalled"sv, move(result));
    };
    if (!data.is_object())
        return;
    if (Application::the().is_banking_profile())
        return fail("Im Banking-Fenster laufen keine Erweiterungen."sv);
    auto encoded = data.as_object().get_string("data"sv);
    // NB: The page sends the file as base64; an extension of more than 32 MB is not one the browser takes.
    if (!encoded.has_value() || encoded->bytes().size() > 44 * MiB)
        return fail("Die Datei ist zu groß."sv);
    auto archive = decode_base64(encoded->bytes_as_string_view());
    if (archive.is_error())
        return fail("Die Datei konnte nicht gelesen werden."sv);
    install_extension_archive(archive.value(), step, data.as_object().get_bool("replace"sv).value_or(false));
}

void SettingsUI::install_extension_archive(ReadonlyBytes archive, InstallStep step, bool replace, Optional<String> const& web_store_id)
{
    JsonObject result;
    auto fail = [&](StringView message) {
        result.set("error"sv, MUST(String::from_utf8(message)));
        async_send_message(step == InstallStep::Inspect ? "extensionInspected"sv : "extensionInstalled"sv, move(result));
    };
    auto& store = Application::extension_store();
    auto package = ExtensionStore::read_package(archive);
    if (package.is_error())
        return fail(error_text(package.error(), "Die Datei ist keine gültige Erweiterung."sv));
    // NB: A file downloaded from the store is installed only if the store signed it for the extension asked for.
    if (web_store_id.has_value() && (package.value().id != *web_store_id || !package.value().from_web_store))
        return fail("Die Datei aus dem Chrome Web Store gehört nicht zu dieser Erweiterung."sv);
    auto replaced = store.extension_replaced_by(package.value());
    if (replaced.is_error())
        return fail(error_text(replaced.error(), "Die Erweiterung kann nicht installiert werden."sv));

    if (step == InstallStep::Inspect) {
        result = describe_extension({}, package.value().manifest);
        result.set("signed"sv, package.value().identity == ExtensionIdentity::SignedCrx);
        result.set("webStore"sv, package.value().from_web_store);
        if (web_store_id.has_value())
            result.set("storeId"sv, *web_store_id);
        // NB: An extension that replaces an installed one keeps its data, so the user is told which one, and must say
        //     so once more when installing.
        if (replaced.value().has_value()) {
            auto const& installed = *replaced.value();
            JsonObject replaces;
            replaces.set("name"sv, installed.manifest.name);
            replaces.set("version"sv, installed.manifest.version);
            replaces.set("access"sv, describe_extension_access(installed.manifest));
            result.set("replaces"sv, move(replaces));
        }
        async_send_message("extensionInspected"sv, move(result));
        return;
    }
    // NB: A page that skipped the question does not replace an installed extension.
    if (replaced.value().has_value() && !replace)
        return fail("Die Erweiterung wurde nicht ersetzt."sv);
    auto id = store.install(archive);
    if (id.is_error())
        return fail(error_text(id.error(), "Die Erweiterung konnte nicht installiert werden."sv));
    result.set("id"sv, id.value());
    Application::extension_host().did_install_extension(id.value());
    async_send_message("extensionInstalled"sv, move(result));
    load_extensions();
}

void SettingsUI::load_unpacked_extension()
{
    if (Application::the().is_banking_profile())
        return;
    Application::the().choose_download_folder({}, [self = NonnullRefPtr { *this }](Optional<ByteString> folder) {
        if (!folder.has_value())
            return;
        JsonObject result;
        auto id = Application::extension_store().install_unpacked(*folder);
        if (id.is_error()) {
            result.set("error"sv, error_text(id.error(), "Die Erweiterung konnte nicht geladen werden."sv));
        } else {
            result.set("id"sv, id.value());
            Application::extension_host().did_install_extension(id.value());
        }
        self->async_send_message("extensionInstalled"sv, move(result));
        self->load_extensions();
    },
        "Ordner der entpackten Erweiterung wählen"_string);
}

void SettingsUI::reload_unpacked_extension(JsonValue const& data)
{
    if (!data.is_string())
        return;
    auto id = data.as_string();
    JsonObject result;
    if (auto reloaded = Application::extension_store().reload_unpacked(id); reloaded.is_error()) {
        result.set("error"sv, error_text(reloaded.error(), "Die Erweiterung konnte nicht neu geladen werden."sv));
    } else {
        // NB: A key added to the manifest gives the extension a new id, under which it starts.
        auto& store = Application::extension_store();
        String started = id;
        if (!store.find(id).has_value() && !store.extensions().is_empty())
            started = store.extensions().last().id;
        Application::extension_host().did_install_extension(started);
        result.set("reloaded"sv, started);
    }
    async_send_message("extensionInstalled"sv, move(result));
    load_extensions();
}

}
