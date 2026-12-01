/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteString.h>
#include <AK/JsonValue.h>
#include <AK/Optional.h>
#include <AK/String.h>
#include <AK/Time.h>
#include <AK/Vector.h>
#include <AK/kmalloc.h>
#include <LibWebView/Forward.h>

namespace WebView {

// An article the user keeps to read later. It holds the text of the reader view, so it can be read without a network.
struct ReadingListEntry {
    u64 id { 0 };
    String url;
    String title;
    Optional<String> byline;
    Optional<String> site_name;
    String content_html;
    u32 word_count { 0 };
    UnixDateTime added_at;
    bool read { false };
};

// The reading list of a profile, kept as JSON beside the profile's other data. A list without a path lives only as long
// as the browser runs, as for a temporary profile.
class WEBVIEW_API ReadingList {
public:
    AK_ALLOC_WITH_KMALLOC;

    static ReadingList create(ByteString path);

    Vector<ReadingListEntry> const& entries() const { return m_entries; }
    Optional<ReadingListEntry const&> find(u64 id) const;
    Optional<ReadingListEntry const&> find_by_url(StringView url) const;

    // Adds the article, or brings a saved one of the same address up to date and to the top. Returns its id.
    u64 add(ReadingListEntry);
    bool remove(u64 id);
    bool set_read(u64 id, bool read);

    // Takes over what a sync brings from the other devices: articles to add or bring up to date, and the addresses of
    // articles removed there. The list is written once.
    void apply_sync(Vector<ReadingListEntry>, Vector<String> const& removed_urls);

    JsonValue serialize_entry(ReadingListEntry const&, bool with_content) const;

private:
    explicit ReadingList(ByteString path);

    void load();
    void persist() const;

    ByteString m_path;
    Vector<ReadingListEntry> m_entries;
    u64 m_next_id { 1 };
};

}
