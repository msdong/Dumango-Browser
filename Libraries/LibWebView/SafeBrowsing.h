/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/ByteString.h>
#include <AK/HashMap.h>
#include <AK/HashTable.h>
#include <AK/Optional.h>
#include <AK/String.h>
#include <AK/Vector.h>
#include <AK/kmalloc.h>
#include <LibURL/URL.h>
#include <LibWebView/Forward.h>

namespace WebView {

enum class SafeBrowsingThreat : u8 {
    Phishing,
    Malware,
    ReportedByUser,
    // A host an online threat list names, without saying whether for phishing or malware.
    Dangerous,
    // No online check could answer for the page, which the banking window then does not open unasked.
    Unverified,
};

struct SafeBrowsingFeed {
    enum class Format : u8 {
        // One URL per line, with or without its scheme.
        URLs,
        // One host per line, which the feed lists with all of its pages.
        Hosts,
    };

    StringView identifier;
    StringView name;
    StringView url;
    SafeBrowsingThreat threat;
    Format format { Format::URLs };
    // Another address that publishes the same list, asked when the first one fails.
    StringView mirror_url {};
    // Whether the URL leads to a manifest: a text that names the files next to it which make up the list.
    bool url_is_manifest { false };
};

struct SafeBrowsingMatch {
    SafeBrowsingThreat threat;
    // The feed that lists the page, or none for a page the user reported.
    Optional<StringView> feed_name;
    // Whether an online check found the page, rather than a list kept on this device.
    bool online { false };
};

// Protection from phishing and malware pages, with lists of known pages that are kept on this device: nothing about the
// pages the user visits leaves it. A page is listed by expressions of its URL in the manner of Google Safe Browsing,
// https://developers.google.com/safe-browsing/v4/urls-hashing: its host and up to four of the domains above it, each
// with its path and query, its path, and up to four leading directories of its path.
class WEBVIEW_API SafeBrowsing {
public:
    AK_ALLOC_WITH_KMALLOC;

    // The free feeds the lists come from: the online malware domains of URLhaus, as malware-filter publishes them, and the
    // community feed of OpenPhish and the active domains of Phishing.Database for phishing.
    static ReadonlySpan<SafeBrowsingFeed> feeds();
    // The URLs of the files a manifest names, each once, or none if it is not one.
    static Vector<URL::URL> parts_of_manifest(URL::URL const& manifest_url, StringView manifest);

    // The URL in the canonical form the lists are kept in, such as "example.com/path?query", or none for a URL that no
    // list can name.
    static Optional<String> canonical_expression(URL::URL const&);
    static Vector<String> lookup_expressions(URL::URL const&);

    // Replaces what the feed lists with the URLs of the text, one per line. Lines starting with # are comments.
    void set_feed_contents(StringView identifier, StringView text);
    // The feed's entries as an index, which loads without parsing the list again. It names the size and time of change
    // of the list it was made from, so an index of another list is not taken for it.
    Optional<ByteBuffer> feed_index(StringView identifier, u64 list_size, i64 list_modified) const;
    // Takes the feed's entries from an index, or returns false, leaving the feed as it was, for one that is damaged or
    // was made from another list.
    bool set_feed_index(StringView identifier, ReadonlyBytes index, u64 list_size, i64 list_modified);
    size_t listed_count() const;
    size_t entry_count(StringView identifier) const;

    Optional<SafeBrowsingMatch> check(URL::URL const&) const;

    // A host the user reported is blocked on this device at once, whatever the feeds list.
    void set_reported_hosts(HashTable<String>);
    // Pages the user chose to open anyway, until the browser quits.
    void allow_until_quit(URL::URL const&);

private:
    // NB: An expression is kept as a 64-bit hash, which keeps lists of hundreds of thousands of entries small.
    static u64 expression_hash(StringView expression);

    struct FeedEntries {
        SafeBrowsingThreat threat;
        StringView name;
        // Sorted, each once.
        Vector<u64> expressions;
    };
    HashMap<StringView, FeedEntries> m_feeds;
    HashTable<String> m_reported_hosts;
    HashTable<String> m_allowed_expressions;
};

}
