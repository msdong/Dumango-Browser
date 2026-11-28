/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteString.h>
#include <AK/String.h>
#include <AK/Vector.h>
#include <LibWebView/Export.h>
#include <LibWebView/Profile.h>

namespace WebView {

// The profiles of this installation as the settings manage them. A profile keeps its folders under its identifier for
// good; its name and color, which the user may change, are kept apart in Profiles.json beside the profiles' folders, so
// renaming moves nothing and no profile's own files are touched.
class WEBVIEW_API ProfileManager {
public:
    struct Entry {
        ByteString id;
        String name;
        String color;
        u64 size { 0 };
        bool is_default { false };
        bool is_banking { false };
        bool is_current { false };
        bool is_running { false };
    };

    ProfileManager(ProfileRoots, ByteString current_id);

    Vector<Entry> profiles() const;

    // Adds a profile with the name and color; its folders come into being when it is first opened.
    ErrorOr<ByteString> create(StringView name, StringView color);
    ErrorOr<void> edit(StringView id, StringView name, StringView color);

    // The folders of a profile the user may delete: neither the default nor the banking profile, nor one that runs.
    // They go to the system's trash, from which the user can bring them back; only the name is forgotten here.
    ErrorOr<Vector<ByteString>> folders_to_delete(StringView id);
    void forget(StringView id);

    static bool is_valid_color(StringView);

private:
    ByteString metadata_path() const;
    ErrorOr<JsonObject> load_metadata() const;
    ErrorOr<void> save_metadata(JsonObject const&) const;
    bool is_running(StringView id) const;
    ByteString folder(ByteString const& root, StringView id) const;

    ProfileRoots m_roots;
    ByteString m_current_id;
};

}
