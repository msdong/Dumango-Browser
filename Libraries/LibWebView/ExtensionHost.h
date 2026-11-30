/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteString.h>
#include <AK/Function.h>
#include <AK/HashMap.h>
#include <AK/JsonObject.h>
#include <AK/JsonValue.h>
#include <AK/String.h>
#include <LibWebView/Export.h>

namespace WebView {

// What the extension APIs ask of the browser, for every extension: its storage now, its messages and tabs later.
class WEBVIEW_API ExtensionHost {
    AK_MAKE_NONCOPYABLE(ExtensionHost);

public:
    AK_ALLOC_WITH_KMALLOC;

    // NB: chrome.storage.local holds 10 MB, as in Chrome, unless the extension asks for unlimitedStorage.
    static constexpr size_t storage_quota = 10 * MiB;
    static constexpr size_t unlimited_storage_quota = 512 * MiB;

    static NonnullOwnPtr<ExtensionHost> create(ByteString storage_directory);

    using Reply = Function<void(Optional<String> result_json, String error)>;
    // A call of the API of an extension: the method and its argument as JSON.
    void handle_call(String const& extension_id, StringView method, JsonValue const& argument, Reply);

    // Forgets what an extension stored, as it is removed.
    void forget_extension(StringView extension_id);

    // Told about changes in an extension's storage, as chrome.storage.onChanged reports them.
    Function<void(String const& extension_id, String const& area, JsonObject const& changes)> on_storage_changed;

private:
    explicit ExtensionHost(ByteString storage_directory);

    struct Area {
        JsonObject items;
        bool loaded { false };
    };
    Area& area(String const& extension_id, StringView name);
    ErrorOr<void> save(String const& extension_id, StringView name, Area const&) const;
    ByteString file_for(StringView extension_id, StringView area) const;

    void storage_get(String const& extension_id, JsonValue const& argument, Reply);
    void storage_set(String const& extension_id, JsonValue const& argument, Reply);
    void storage_remove(String const& extension_id, JsonValue const& argument, Reply, bool clear);

    ByteString m_storage_directory;
    HashMap<String, Area> m_areas;
};

}
