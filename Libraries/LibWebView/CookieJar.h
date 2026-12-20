/*
 * Copyright (c) 2021-2026, Tim Flynn <trflynn89@ladybird.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Function.h>
#include <AK/HashMap.h>
#include <AK/HashTable.h>
#include <AK/Optional.h>
#include <AK/String.h>
#include <AK/StringView.h>
#include <AK/Time.h>
#include <AK/Traits.h>
#include <LibCore/Timer.h>
#include <LibDatabase/Forward.h>
#include <LibHTTP/Cookie/Cookie.h>
#include <LibRequests/CacheSizes.h>
#include <LibURL/Forward.h>
#include <LibWebCommon/Forward.h>
#include <LibWebView/BrowsingSession.h>
#include <LibWebView/Forward.h>

namespace WebView {

struct CookieStorageKey {
    bool operator==(CookieStorageKey const&) const = default;

    String name;
    String domain;
    bool host_only { false };
    String path;
    Utf16String partition_key;
};

// The cookies of one domain attribute (or host, for host-only cookies) in one partition. A retrieval only looks at the
// domains its host domain-matches, so the jar finds them without walking every cookie it holds.
struct CookieDomainIndexKey {
    bool operator==(CookieDomainIndexKey const&) const = default;

    String domain;
    Utf16String partition_key;
};

// What the jar holds for one site, the site being a registrable domain or a host of its own.
struct CookieSiteUsage {
    size_t cookies { 0 };
    u64 size { 0 };
    UnixDateTime last_access_time { UnixDateTime::earliest() };
};

class WEBVIEW_API CookieJar {
public:
    AK_ALLOC_WITH_KMALLOC;

    static ErrorOr<Database::MigrationOutcome> migrate_schema(Database::Database&, Database::MigrationMode = Database::MigrationMode::Apply);

    // A session cookie lasts until the browser quits, so only a browser that restores the previous session, as other
    // browsers do, keeps it on disk for the next start. Otherwise it is only in memory.
    enum class KeepSessionCookies : bool {
        No,
        Yes,
    };
    // With a key, the values of the cookies are sealed with it on the disk (AES-256-GCM); values written before are
    // sealed once they are read.
    static ErrorOr<NonnullOwnPtr<CookieJar>> create(Database::Database&, KeepSessionCookies = KeepSessionCookies::Yes, Optional<ByteBuffer> value_key = {});
    static NonnullOwnPtr<CookieJar> create(IsPrivate = IsPrivate::No);

    ~CookieJar();

    // A context of nothing stands for a first-party context, as for the UI process's own requests. A third-party context
    // only uses the cookies set in a third-party context under the same top-level site. See HTTP::Cookie::PartitionContext.
    String get_cookie(URL::URL const& url, HTTP::Cookie::Source source, Optional<HTTP::Cookie::PartitionContext> const&, HTTP::Cookie::SameSiteContext);
    void set_cookie(URL::URL const& url, HTTP::Cookie::ParsedCookie const& parsed_cookie, HTTP::Cookie::Source source, Optional<HTTP::Cookie::PartitionContext> const&, HTTP::Cookie::SameSiteContext);
    void update_cookie(HTTP::Cookie::Cookie);
    ErrorOr<void> set_cookie_from_devtools(URL::URL const&, Optional<CookieStorageKey> old_key, HTTP::Cookie::Cookie);
    bool delete_cookie(CookieStorageKey const&);
    void dump_cookies();
    Vector<HTTP::Cookie::Cookie> get_all_cookies();
    Vector<HTTP::Cookie::Cookie> get_all_cookies_webdriver(URL::URL const& url, Optional<HTTP::Cookie::PartitionContext> const& = {});
    Vector<HTTP::Cookie::Cookie> get_all_cookies_cookiestore(URL::URL const& url, Optional<HTTP::Cookie::PartitionContext> const&, HTTP::Cookie::SameSiteContext);
    Optional<HTTP::Cookie::Cookie> get_named_cookie(URL::URL const& url, StringView name);
    void expire_cookies_with_time_offset(AK::Duration);
    void delete_all_cookies(URL::URL const&);
    // Deletes the cookies of every host of the site, the site being a registrable domain or a host of its own, along
    // with the cookies other sites set while embedded in it. Returns how many were deleted.
    size_t delete_cookies_for_site(StringView site);
    // https://w3c.github.io/webappsec-clear-site-data/#clear-cookies
    size_t delete_cookies_for_registered_domain(StringView registered_domain);
    // The cookies of each site, keyed by the site of the cookie's domain. A partitioned cookie counts for the site that
    // set it; deleting the site its partition belongs to removes it too.
    HashMap<String, CookieSiteUsage> usage_by_site() const;
    void expire_cookies_accessed_since(UnixDateTime since);
    Requests::CacheSizes estimate_storage_size_accessed_since(UnixDateTime since) const;

    // https://privacycg.github.io/storage-access/
    // A site embedded in another that the user let use its own cookies there gets them, rather than its partition for
    // the top-level site, until the grant ends. Both sites are serialized as for partitioning (scheme://site). A grant
    // that does not last ends with the browsing session; one that lasts is kept for its time, which renews it.
    enum class StorageAccessGrantLasts : bool {
        No,
        Yes,
    };
    void grant_storage_access(String const& top_level_site, String const& embedded_site, StorageAccessGrantLasts);
    bool has_storage_access(String const& top_level_site, String const& embedded_site) const;
    static constexpr AK::Duration STORAGE_ACCESS_GRANT_LIFETIME = AK::Duration::from_seconds(30ll * 24 * 60 * 60);

    // The sites the user interacted with as top-level pages, which the storage access heuristics trust as first
    // parties. As with Firefox's user-interaction permission, an interaction counts for 45 days. A private window's
    // interactions end with it; clearing a site's data or recent data forgets them.
    void record_top_level_interaction(String const& site, StorageAccessGrantLasts);
    bool had_top_level_interaction(String const& site) const;
    static constexpr AK::Duration TOP_LEVEL_INTERACTION_LIFETIME = AK::Duration::from_seconds(45ll * 24 * 60 * 60);

private:
    struct Statements {
        Database::StatementID insert_cookie { 0 };
        Database::StatementID expire_cookie { 0 };
        Database::StatementID select_all_cookies { 0 };
        Database::StatementID delete_session_cookies { 0 };
        Database::StatementID insert_storage_access_grant { 0 };
        Database::StatementID delete_storage_access_grant { 0 };
        Database::StatementID select_storage_access_grants { 0 };
        Database::StatementID insert_top_level_interaction { 0 };
        Database::StatementID delete_top_level_interaction { 0 };
        Database::StatementID select_top_level_interactions { 0 };
    };

    struct TopLevelInteraction {
        UnixDateTime interacted_at;
        UnixDateTime stored_at;
        bool persistent { false };
    };
    static ErrorOr<void> prepare_top_level_interaction_statements(Database::Database&, Statements&);
    void load_top_level_interactions();
    void forget_top_level_interactions(Function<bool(StringView site, TopLevelInteraction const&)> const&);

    struct StorageAccessGrant {
        UnixDateTime granted_at;
        UnixDateTime expiry;
        bool persistent { false };
    };
    static String storage_access_grant_key(StringView top_level_site, StringView embedded_site);
    Utf16String partition_key_for(URL::URL const&, Optional<HTTP::Cookie::PartitionContext> const&) const;
    void forget_storage_access_grants(Function<bool(StringView top_level_site, StringView embedded_site, StorageAccessGrant const&)> const&);

    class WEBVIEW_API TransientStorage {
    public:
        using Cookies = HashMap<CookieStorageKey, HTTP::Cookie::Cookie>;

        explicit TransientStorage(IsPrivate);

        void set_cookies(Cookies);
        void set_cookie(CookieStorageKey, HTTP::Cookie::Cookie);
        Optional<HTTP::Cookie::Cookie const&> get_cookie(CookieStorageKey const&);

        size_t size() const { return m_cookies.size(); }
        size_t index_size() const { return m_domain_index.size(); }

        UnixDateTime purge_expired_cookies(Optional<AK::Duration> offset = {});
        void expire_and_purge_cookies_accessed_since(UnixDateTime since);

        Requests::CacheSizes estimate_storage_size_accessed_since(UnixDateTime since) const;

        auto take_dirty_cookies() { return move(m_dirty_cookies); }

        template<typename Callback>
        void for_each_cookie(Callback callback) const
        {
            for (auto const& it : m_cookies)
                callback(it.value);
        }

        // Calls back for every cookie of the partition whose domain the host could domain-match: The host itself and
        // each of its parent domains.
        template<typename Callback>
        void for_each_cookie_for_host(StringView host, Utf16String const& partition_key, Callback callback)
        {
            auto visit_domain = [&](StringView domain) {
                auto keys = m_domain_index.get(CookieDomainIndexKey { MUST(String::from_utf8(domain)), partition_key });
                if (!keys.has_value())
                    return;
                for (auto const& key : *keys) {
                    if (auto cookie = m_cookies.get(key); cookie.has_value())
                        callback(*cookie);
                }
            };

            visit_domain(host);
            for (size_t i = 0; i < host.length(); ++i) {
                if (host[i] == '.' && i + 1 < host.length())
                    visit_domain(host.substring_view(i + 1));
            }
        }

        template<typename Callback>
        void for_each_cookie(Callback callback)
        {
            using ReturnType = InvokeResult<Callback, HTTP::Cookie::Cookie&>;

            for (auto& it : m_cookies) {
                if constexpr (IsSame<ReturnType, IterationDecision>) {
                    if (callback(it.value) == IterationDecision::Break)
                        return;
                } else {
                    static_assert(IsSame<ReturnType, void>);
                    callback(it.value);
                }
            }
        }

    private:
        using CookieEntry = decltype(declval<Cookies>().take_all_matching(nullptr))::ValueType;
        void send_cookie_changed_notifications(ReadonlySpan<CookieEntry>, bool inform_web_view_about_changed_domains = true);

        void add_to_index(CookieStorageKey const&);
        void remove_from_index(CookieStorageKey const&);
        void rebuild_index();

        IsPrivate m_is_private { IsPrivate::No };
        Cookies m_cookies;
        Cookies m_dirty_cookies;
        HashMap<CookieDomainIndexKey, HashTable<CookieStorageKey>> m_domain_index;
    };

    struct WEBVIEW_API PersistedStorage {
        void insert_cookie(HTTP::Cookie::Cookie const& cookie);
        TransientStorage::Cookies select_all_cookies();
        String sealed_value(String const&) const;
        Optional<String> opened_value(String const&, bool& was_plain) const;

        NonnullRefPtr<Database::Database> database;
        Statements statements;
        RefPtr<Core::Timer> synchronization_timer {};
        KeepSessionCookies keep_session_cookies { KeepSessionCookies::Yes };
        Optional<ByteBuffer> value_key {};
        Vector<HTTP::Cookie::Cookie> cookies_to_seal {};
    };

    CookieJar(Optional<PersistedStorage>, IsPrivate);

    AK_MAKE_NONCOPYABLE(CookieJar);
    AK_MAKE_NONMOVABLE(CookieJar);

    enum class MatchingCookiesSpecMode {
        RFC6265,
        WebDriver,
    };

    Vector<HTTP::Cookie::Cookie> get_matching_cookies(URL::URL const& url, HTTP::Cookie::Source source, Utf16String const& partition_key, HTTP::Cookie::SameSiteContext, MatchingCookiesSpecMode mode = MatchingCookiesSpecMode::RFC6265);

    Optional<PersistedStorage> m_persisted_storage;
    TransientStorage m_transient_storage;
    HashMap<String, StorageAccessGrant> m_storage_access_grants;
    HashMap<String, TopLevelInteraction> m_top_level_interactions;
};

}

template<>
struct AK::Traits<WebView::CookieDomainIndexKey> : public AK::DefaultTraits<WebView::CookieDomainIndexKey> {
    static unsigned hash(WebView::CookieDomainIndexKey const& key)
    {
        return pair_int_hash(key.domain.hash(), key.partition_key.hash());
    }
};

template<>
struct AK::Traits<WebView::CookieStorageKey> : public AK::DefaultTraits<WebView::CookieStorageKey> {
    static unsigned hash(WebView::CookieStorageKey const& key)
    {
        unsigned hash = 0;
        hash = pair_int_hash(hash, key.name.hash());
        hash = pair_int_hash(hash, key.domain.hash());
        hash = pair_int_hash(hash, key.host_only);
        hash = pair_int_hash(hash, key.path.hash());
        hash = pair_int_hash(hash, key.partition_key.hash());
        return hash;
    }
};
