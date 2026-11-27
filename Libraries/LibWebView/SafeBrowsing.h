/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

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
};

struct SafeBrowsingFeed {
    StringView identifier;
    StringView name;
    StringView url;
    SafeBrowsingThreat threat;
};

struct SafeBrowsingMatch {
    SafeBrowsingThreat threat;
    // The feed that lists the page, or none for a page the user reported.
    Optional<StringView> feed_name;
};

// Protection from phishing and malware pages, with lists of known pages that are kept on this device: nothing about the
// pages the user visits leaves it. A page is listed by expressions of its URL in the manner of Google Safe Browsing,
// https://developers.google.com/safe-browsing/v4/urls-hashing: its host and up to four of the domains above it, each
// with its path and query, its path, and up to four leading directories of its path.
class WEBVIEW_API SafeBrowsing {
public:
    AK_ALLOC_WITH_KMALLOC;

    // The free feeds the lists come from: URLhaus by abuse.ch for malware and the community feed of OpenPhish for
    // phishing. Each is a text file with one URL per line.
    static ReadonlySpan<SafeBrowsingFeed> feeds();

    // The URL in the canonical form the lists are kept in, such as "example.com/path?query", or none for a URL that no
    // list can name.
    static Optional<String> canonical_expression(URL::URL const&);
    static Vector<String> lookup_expressions(URL::URL const&);

    // Replaces what the feed lists with the URLs of the text, one per line. Lines starting with # are comments.
    void set_feed_contents(StringView identifier, StringView text);
    size_t listed_count() const;

    Optional<SafeBrowsingMatch> check(URL::URL const&) const;

    // A host the user reported is blocked on this device at once, whatever the feeds list.
    void set_reported_hosts(HashTable<String>);
    // Pages the user chose to open anyway, until the browser quits.
    void allow_until_quit(URL::URL const&);

private:
    struct FeedEntries {
        SafeBrowsingThreat threat;
        StringView name;
        HashTable<String> expressions;
    };
    HashMap<StringView, FeedEntries> m_feeds;
    HashTable<String> m_reported_hosts;
    HashTable<String> m_allowed_expressions;
};

}
