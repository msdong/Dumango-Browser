/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/ByteString.h>
#include <AK/HashMap.h>
#include <AK/Optional.h>
#include <AK/String.h>
#include <AK/Time.h>
#include <AK/Vector.h>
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

    bool applies_to(URL::URL const&, bool is_top_level) const;
};

// https://developer.chrome.com/docs/extensions/reference/manifest, the members the browser supports.
struct WEBVIEW_API ExtensionManifest {
    u8 manifest_version { 3 };
    String name;
    String version;
    String description;
    Optional<String> gecko_id;
    Vector<ContentScript> content_scripts;
    Optional<String> background_service_worker;
    Vector<String> background_scripts;
    // A page of version 2 that runs the background scripts it loads.
    Optional<String> background_page;
    Optional<String> action_popup;
    Optional<String> action_title;
    Optional<String> options_page;
    Vector<String> permissions;
    Vector<String> host_permissions;
    // The largest icon, by its path in the extension.
    Optional<String> icon;

    static ErrorOr<ExtensionManifest> parse(HashMap<String, ByteBuffer> const& files);
};

struct WEBVIEW_API InstalledExtension {
    String id;
    ExtensionManifest manifest;
    bool enabled { true };
    UnixDateTime installed_at;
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

    // Installs the extension of an archive, or updates the one with the same id, and returns its id.
    ErrorOr<String> install(ReadonlyBytes archive);
    ErrorOr<void> uninstall(StringView id);
    ErrorOr<void> set_enabled(StringView id, bool);

    // A file of an installed extension, read from the disk.
    ErrorOr<ByteBuffer> read_file(StringView id, StringView path) const;

    // The content scripts of the enabled extensions that apply to a document, with their sources.
    struct ResolvedContentScript {
        String extension_id;
        ContentScriptRunAt run_at { ContentScriptRunAt::DocumentIdle };
        Vector<String> js_sources;
        Vector<String> css_sources;
    };
    Vector<ResolvedContentScript> content_scripts_for(URL::URL const&, bool is_top_level) const;
    bool has_enabled_content_scripts() const;
    // What the API of an extension knows about it: its id, the manifest's basics and its messages, as JSON.
    String context_json_for(StringView id) const;
    // Whether an enabled extension's content scripts may run in a document at the URL, which lets that document's
    // process speak for the extension.
    bool runs_content_scripts_on(StringView id, URL::URL const&) const;

    Function<void()> on_change;

private:
    explicit ExtensionStore(ByteString directory);
    void load();
    ErrorOr<void> save() const;
    ByteString directory_of(StringView id) const;

    ByteString m_directory;
    Vector<InstalledExtension> m_extensions;
};

}
