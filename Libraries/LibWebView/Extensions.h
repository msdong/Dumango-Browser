/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/ByteString.h>
#include <AK/HashMap.h>
#include <AK/JsonObject.h>
#include <AK/JsonValue.h>
#include <AK/Optional.h>
#include <AK/String.h>
#include <AK/Time.h>
#include <AK/Vector.h>
#include <LibHTTP/Header.h>
#include <LibURL/URL.h>
#include <LibWebView/Export.h>

namespace WebView {

// The files of a ZIP archive, or of a Chrome extension's CRX3 file, which is one with a header in front, by their
// paths. Only files that unpack within the given limits are read; paths that would leave the archive are refused.
WEBVIEW_API ErrorOr<HashMap<String, ByteBuffer>> read_extension_archive(ReadonlyBytes);

// https://developer.chrome.com/docs/extensions/develop/concepts/match-patterns
WEBVIEW_API bool match_pattern_is_valid(StringView pattern);
WEBVIEW_API bool match_pattern_matches(StringView pattern, URL::URL const&);

enum class ContentScriptRunAt : u8 {
    DocumentStart,
    DocumentEnd,
    DocumentIdle,
};

// https://developer.chrome.com/docs/extensions/reference/manifest/content-scripts
struct WEBVIEW_API ContentScript {
    Vector<String> matches;
    Vector<String> exclude_matches;
    Vector<String> js;
    Vector<String> css;
    ContentScriptRunAt run_at { ContentScriptRunAt::DocumentIdle };
    bool all_frames { false };
    // https://developer.chrome.com/docs/extensions/reference/api/scripting#type-ExecutionWorld: "MAIN" runs the
    // scripts in the page's own JavaScript world, without the extension's API.
    bool main_world { false };

    bool applies_to(URL::URL const&, bool is_top_level) const;
};

// https://developer.chrome.com/docs/extensions/reference/manifest, the members the browser supports.
struct WEBVIEW_API ExtensionManifest {
    u8 manifest_version { 3 };
    String name;
    String version;
    String description;
    Optional<String> gecko_id;
    // The base64 of the public key in the manifest, from which Chrome derives the extension's id.
    Optional<String> key;
    Vector<ContentScript> content_scripts;
    Optional<String> background_service_worker;
    Vector<String> background_scripts;
    // A page of version 2 that runs the background scripts it loads.
    Optional<String> background_page;
    // The background scripts or service worker are JavaScript modules.
    bool background_is_module { false };
    // Whether the extension has a button in the toolbar, with a popup or without one.
    bool has_action { false };
    Optional<String> action_popup;
    Optional<String> action_title;
    // The largest icon of the button, by its path in the extension.
    Optional<String> action_icon;
    Optional<String> options_page;
    Vector<String> permissions;
    Vector<String> host_permissions;
    // https://developer.chrome.com/docs/extensions/reference/api/permissions: what the extension may ask for later,
    // which the user grants one request at a time.
    Vector<String> optional_permissions;
    Vector<String> optional_host_permissions;
    // The largest icon, by its path in the extension.
    Optional<String> icon;
    // https://developer.chrome.com/docs/extensions/reference/manifest/web-accessible-resources: files that web pages
    // may load, as globs, with the pages they may be loaded by.
    struct WebAccessibleResources {
        Vector<String> resources;
        Vector<String> matches;
    };
    Vector<WebAccessibleResources> web_accessible_resources;
    // https://developer.chrome.com/docs/extensions/reference/manifest/content-security-policy, for the extension's pages.
    Optional<String> content_security_policy;

    // https://developer.chrome.com/docs/extensions/reference/manifest/declarative-net-request: the extension's static
    // rulesets, by their paths in the extension.
    struct RuleResource {
        String id;
        String path;
        bool enabled { false };
    };
    Vector<RuleResource> rule_resources;

    bool is_web_accessible(StringView path, Optional<URL::URL const&> requesting_document) const;
    bool has_permission(StringView permission) const { return permissions.contains_slow(permission); }
    bool has_host_permission(URL::URL const&) const;

    static ErrorOr<ExtensionManifest> parse(HashMap<String, ByteBuffer> const& files);
};

// The id the browser gave extensions before it named them as Chrome does, from the gecko id or else the name. Extensions
// installed under such an id keep it, and an update of the same extension replaces them.
WEBVIEW_API String extension_id_of(ExtensionManifest const&);

// How the browser knows who an extension is: by the signature of its CRX file, by the key in its manifest, by the folder
// it was loaded from, or, for archives with neither, by the id of extension_id_of().
enum class ExtensionIdentity : u8 {
    Legacy,
    ManifestKey,
    SignedCrx,
    Unpacked,
};

struct WEBVIEW_API InstalledExtension {
    String id;
    ExtensionManifest manifest;
    bool enabled { true };
    UnixDateTime installed_at;
    // The optional permissions and hosts the user granted, which the manifest's lists hold too while they are granted.
    Vector<String> granted_permissions;
    Vector<String> granted_host_permissions;
    ExtensionIdentity identity { ExtensionIdentity::Legacy };
    // Whether the extension's button sits in the toolbar rather than only in the extensions menu.
    bool pinned { true };
    // An extension loaded from a folder runs from that folder, which the browser never changes or deletes.
    Optional<ByteString> unpacked_path;
    // Whether the Chrome Web Store signed it; only those are updated from the store, and only by files it signed.
    bool from_web_store { false };
    // A newer version from the store that asks for more than the installed one, which waits for the user.
    Optional<String> pending_update_version;
};

// What the browser makes of an archive before installing it: its manifest, its files and who it is.
struct WEBVIEW_API ExtensionPackage {
    ExtensionManifest manifest;
    HashMap<String, ByteBuffer> files;
    String id;
    ExtensionIdentity identity { ExtensionIdentity::Legacy };
    bool from_web_store { false };
};

// The extensions of a profile, each in a directory of its own named by its id.
class WEBVIEW_API ExtensionStore {
    AK_MAKE_NONCOPYABLE(ExtensionStore);

public:
    AK_ALLOC_WITH_KMALLOC;

    static constexpr size_t maximum_extensions = 50;

    static NonnullOwnPtr<ExtensionStore> create(ByteString directory);

    Vector<InstalledExtension> const& extensions() const { return m_extensions; }
    Optional<InstalledExtension const&> find(StringView id) const;

    // Reads and checks an archive: a CRX3 file's signatures must all be valid, and its id is that of its key.
    static ErrorOr<ExtensionPackage> read_package(ReadonlyBytes archive);
    // The installed extension that an archive would replace, or an error when it may not replace the one with its id,
    // as an unsigned archive may not replace a signed extension.
    ErrorOr<Optional<InstalledExtension const&>> extension_replaced_by(ExtensionPackage const&) const;
    // Installs the extension of an archive, or updates the one it replaces, and returns its id.
    ErrorOr<String> install(ReadonlyBytes archive);
    // Loads the extension in a folder, as Chrome's "Load unpacked" does, or loads it again after it changed.
    ErrorOr<String> install_unpacked(ByteString const& folder);
    ErrorOr<void> reload_unpacked(StringView id);
    ErrorOr<void> set_pinned(StringView id, bool);
    ErrorOr<void> set_pending_update(StringView id, Optional<String> version);
    ErrorOr<void> uninstall(StringView id);
    ErrorOr<void> set_enabled(StringView id, bool);
    // Grants or takes back optional permissions and hosts of the manifest; others are refused.
    ErrorOr<void> grant_optional(StringView id, Vector<String> const& permissions, Vector<String> const& hosts);
    ErrorOr<void> revoke_optional(StringView id, Vector<String> const& permissions, Vector<String> const& hosts);
    static bool grant_optional_in_memory(InstalledExtension&, Vector<String> const& permissions, Vector<String> const& hosts);

    // A file of an installed extension, read from the disk.
    ErrorOr<ByteBuffer> read_file(StringView id, StringView path) const;

    // https://developer.chrome.com/docs/extensions/reference/api/runtime#method-getURL: a file of an enabled extension
    // at dumango-extension://<id>/<path>, with its headers. Only the extension's own pages may load all its files; others
    // only those it makes web accessible, which the requesting document's URL decides in version 3.
    struct FileResponse {
        ByteBuffer body;
        Vector<HTTP::Header> headers;
    };
    enum class Requester : u8 {
        Extension,
        Other,
    };
    ErrorOr<FileResponse> file_response(URL::URL const&, Requester, Optional<URL::URL const&> requesting_document = {}) const;
    // The page that runs an extension's background scripts or worker, when it has some.
    static constexpr auto generated_background_page = "_generated_background_page.html"sv;
    Optional<URL::URL> background_url(StringView id) const;
    static URL::URL url_for(StringView id, StringView path);
    // The id of the extension of a dumango-extension:// URL.
    static Optional<String> id_of(URL::URL const&);

    // The content scripts of the enabled extensions that apply to a document, with their sources.
    struct ResolvedContentScript {
        String extension_id;
        ContentScriptRunAt run_at { ContentScriptRunAt::DocumentIdle };
        bool main_world { false };
        Vector<String> js_sources;
        Vector<String> css_sources;
    };
    Vector<ResolvedContentScript> content_scripts_for(URL::URL const&, bool is_top_level) const;
    bool has_enabled_content_scripts() const;
    // What the API of an extension knows about it: its id, the manifest's basics and its messages, as JSON.
    String context_json_for(StringView id) const;
    // The extension's manifest.json as it is, and its messages for the browser's language.
    JsonValue manifest_json_for(StringView id) const;
    JsonObject messages_for(StringView id) const;
    // Whether an enabled extension's content scripts may run in a document at the URL, which lets that document's
    // process speak for the extension.
    bool runs_content_scripts_on(StringView id, URL::URL const&) const;

    Function<void()> on_change;

private:
    explicit ExtensionStore(ByteString directory);
    void load();
    ErrorOr<void> save() const;
    ByteString directory_of(StringView id) const;
    static ErrorOr<ExtensionManifest> read_manifest_from(ByteString const& root, bool skip_links);

    ByteString m_directory;
    Vector<InstalledExtension> m_extensions;
    mutable HashMap<String, String> m_content_contexts;
};

}
