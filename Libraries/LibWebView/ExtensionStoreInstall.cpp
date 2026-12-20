/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibFileSystem/FileSystem.h>
#include <LibWebView/ExtensionCrx.h>
#include <LibWebView/Extensions.h>

namespace WebView {

ErrorOr<ExtensionPackage> ExtensionStore::read_package(ReadonlyBytes archive)
{
    // NB: A CRX3 file is checked before anything of it is read: a file whose signatures fail is no extension at all.
    auto crx = TRY(verify_crx3(archive));
    auto files = read_extension_archive(archive);
    if (files.is_error()) {
        if (auto reason = files.error().string_literal(); reason == "The archive unpacks to too much"sv || reason == "The archive has too many files"sv)
            return Error::from_string_literal("Die Erweiterung ist zu groß (entpackt über 1 GB oder zu viele Dateien).");
        return Error::from_string_literal("Die Datei ist keine gültige Erweiterung.");
    }
    auto manifest = ExtensionManifest::parse(files.value());
    if (manifest.is_error())
        return Error::from_string_literal("Das Manifest der Erweiterung ist ungültig oder wird nicht unterstützt.");

    ExtensionPackage package { .manifest = manifest.release_value(), .files = files.release_value(), .id = {}, .identity = ExtensionIdentity::Legacy };
    if (crx.id.has_value()) {
        package.id = *crx.id;
        package.identity = ExtensionIdentity::SignedCrx;
        package.from_web_store = crx.from_web_store;
    } else if (auto key_id = package.manifest.key.has_value() ? chrome_extension_id_from_manifest_key(*package.manifest.key) : Optional<String> {}; key_id.has_value()) {
        package.id = *key_id;
        package.identity = ExtensionIdentity::ManifestKey;
    } else {
        package.id = extension_id_of(package.manifest);
    }
    return package;
}

ErrorOr<Optional<InstalledExtension const&>> ExtensionStore::extension_replaced_by(ExtensionPackage const& package) const
{
    if (auto installed = find(package.id); installed.has_value()) {
        if (installed->unpacked_path.has_value())
            return Error::from_string_literal("Diese Erweiterung ist schon aus einem Ordner geladen. Entferne sie dort zuerst.");
        // NB: Only a file signed with the same key may replace an extension whose signature the browser checked; its id
        //     alone is no proof, since anyone can write a key into a manifest.
        if (installed->identity == ExtensionIdentity::SignedCrx && package.identity != ExtensionIdentity::SignedCrx)
            return Error::from_string_literal("Die installierte Erweiterung ist signiert; nur eine signierte CRX-Datei mit demselben Schlüssel darf sie ersetzen.");
        // NB: An extension from the Chrome Web Store is updated only by files the store signed, as in Chrome.
        if (installed->from_web_store && !package.from_web_store)
            return Error::from_string_literal("Die installierte Erweiterung stammt aus dem Chrome Web Store; nur eine Datei aus dem Store darf sie ersetzen.");
        return installed;
    }
    // NB: Extensions installed before the browser named extensions as Chrome does keep their old id and their data; an
    //     update of the same extension replaces them, which the user confirms.
    auto legacy_id = extension_id_of(package.manifest);
    if (legacy_id != package.id) {
        if (auto installed = find(legacy_id); installed.has_value() && installed->identity == ExtensionIdentity::Legacy && !installed->unpacked_path.has_value())
            return installed;
    }
    return Optional<InstalledExtension const&> {};
}

ErrorOr<String> ExtensionStore::install_unpacked(ByteString const& folder)
{
    if (m_directory.is_empty())
        return Error::from_string_literal("Dieses Profil kann keine Erweiterungen installieren.");
    auto real = FileSystem::real_path(folder);
    if (real.is_error() || !FileSystem::is_directory(real.value()))
        return Error::from_string_literal("Der Ordner ist nicht lesbar.");
    auto path = real.release_value();
    if (!FileSystem::exists(LexicalPath::join(path, "manifest.json"sv).string()))
        return Error::from_string_literal("Im Ordner liegt keine manifest.json.");
    auto manifest = read_manifest_from(path, true);
    if (manifest.is_error())
        return Error::from_string_literal("Das Manifest der Erweiterung ist ungültig oder wird nicht unterstützt.");

    // https://developer.chrome.com/docs/extensions/reference/manifest/key: a folder with a key in its manifest keeps the
    // id of the published extension; otherwise the id comes from the folder's path, as in Chrome.
    Optional<String> id;
    if (manifest.value().key.has_value())
        id = chrome_extension_id_from_manifest_key(*manifest.value().key);
    if (!id.has_value())
        id = chrome_extension_id_from_path(path);

    for (auto& extension : m_extensions) {
        if (extension.id != *id)
            continue;
        if (!extension.unpacked_path.has_value())
            return Error::from_string_literal("Eine installierte Erweiterung hat dieselbe Kennung. Entferne sie zuerst.");
        extension.unpacked_path = path;
        auto old_permissions = extension.granted_permissions;
        auto old_hosts = extension.granted_host_permissions;
        extension.manifest = manifest.release_value();
        extension.granted_permissions.clear();
        extension.granted_host_permissions.clear();
        grant_optional_in_memory(extension, old_permissions, old_hosts);
        TRY(save());
        return *id;
    }
    if (m_extensions.size() >= maximum_extensions)
        return Error::from_string_literal("Es sind schon 50 Erweiterungen installiert.");
    m_extensions.append(InstalledExtension {
        .id = *id,
        .manifest = manifest.release_value(),
        .enabled = true,
        .installed_at = UnixDateTime::now(),
        .granted_permissions = {},
        .granted_host_permissions = {},
        .identity = ExtensionIdentity::Unpacked,
        .pinned = true,
        .unpacked_path = path,
        .from_web_store = false,
        .pending_update_version = {},
    });
    TRY(save());
    return *id;
}

ErrorOr<void> ExtensionStore::reload_unpacked(StringView id)
{
    auto extension = find(id);
    if (!extension.has_value() || !extension->unpacked_path.has_value())
        return Error::from_string_literal("Diese Erweiterung wurde nicht aus einem Ordner geladen.");
    auto path = *extension->unpacked_path;
    auto new_id = TRY(install_unpacked(path));
    // NB: A key added to or taken from the manifest changes the id; the extension under the old id goes.
    if (new_id != id)
        TRY(uninstall(id));
    return {};
}

ErrorOr<void> ExtensionStore::set_pinned(StringView id, bool pinned)
{
    for (auto& extension : m_extensions) {
        if (extension.id != id)
            continue;
        if (extension.pinned == pinned)
            return {};
        extension.pinned = pinned;
        return save();
    }
    return Error::from_string_literal("No such extension");
}

ErrorOr<void> ExtensionStore::set_pending_update(StringView id, Optional<String> version)
{
    for (auto& extension : m_extensions) {
        if (extension.id != id)
            continue;
        if (extension.pending_update_version == version)
            return {};
        extension.pending_update_version = move(version);
        return save();
    }
    return Error::from_string_literal("No such extension");
}

}
