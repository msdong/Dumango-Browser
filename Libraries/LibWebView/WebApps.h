/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/ByteString.h>
#include <AK/Optional.h>
#include <AK/String.h>
#include <AK/Time.h>
#include <AK/Vector.h>
#include <LibGfx/Color.h>
#include <LibURL/URL.h>
#include <LibWebView/Forward.h>

namespace WebView {

// https://www.w3.org/TR/appmanifest/
struct WebAppManifestIcon {
    URL::URL src;
    // The larger side the icon says it has, or 0 for "any" or no size given.
    u32 size { 0 };
    bool is_png { false };
    bool is_maskable_only { false };
};

struct WEBVIEW_API WebAppManifest {
    URL::URL manifest_url;
    // The app's identity: its id, or else its start URL, without a fragment.
    URL::URL id;
    String name;
    URL::URL start_url;
    URL::URL scope;
    String display;
    Optional<Gfx::Color> theme_color;
    Optional<Gfx::Color> background_color;
    Vector<WebAppManifestIcon> icons;

    // The icon to install the app with: a PNG, the size closest to 256 pixels from above.
    Optional<WebAppManifestIcon> best_icon() const;
};

// Processes a manifest as the specification says, for the document that linked to it. It gives nothing for a
// manifest the browser does not offer to install: one without a name or a usable icon, or whose start URL is not of
// the document's origin.
WEBVIEW_API Optional<WebAppManifest> process_web_app_manifest(StringView json, URL::URL const& manifest_url, URL::URL const& document_url);

// Whether the bytes are a PNG image no larger than the browser keeps for an app's icon.
WEBVIEW_API bool is_acceptable_web_app_icon(ReadonlyBytes);

struct WEBVIEW_API InstalledWebApp {
    String id;
    String name;
    URL::URL start_url;
    URL::URL scope;
    Optional<Gfx::Color> theme_color;
    ByteString icon_path;
    UnixDateTime installed_at;

    bool is_in_scope(URL::URL const&) const;
};

// The apps the user installed, kept in the profile as JSON readable by the user alone, with their icons beside it.
class WEBVIEW_API WebAppStore {
public:
    AK_ALLOC_WITH_KMALLOC;

    static NonnullOwnPtr<WebAppStore> create(ByteString directory);

    Vector<InstalledWebApp> const& apps() const { return m_apps; }
    Optional<InstalledWebApp const&> find(StringView id) const;
    Optional<InstalledWebApp const&> find_for_url(URL::URL const&) const;

    ErrorOr<InstalledWebApp> install(WebAppManifest const&, ReadonlyBytes icon_png);
    ErrorOr<void> uninstall(StringView id);

    // A file name made from the app's identity that a launcher or shortcut can be named after.
    static ByteString file_name_for(StringView id);

private:
    explicit WebAppStore(ByteString directory);
    void load();
    ErrorOr<void> save() const;

    ByteString m_directory;
    Vector<InstalledWebApp> m_apps;
};

}
