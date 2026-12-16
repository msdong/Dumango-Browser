/*
 * Copyright (c) 2026, Goozerin
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/HashMap.h>
#include <AK/Time.h>
#include <LibCore/Timer.h>
#include <LibHTTP/NetworkIsolationKey.h>
#include <RequestServer/CURL.h>
#include <RequestServer/SiteConnectionShare.h>

namespace RequestServer {

// curl closes idle connections after two minutes when it next looks at a pool; an unused partition is dropped after
// the same time, which closes its connections even if nothing asks for them again.
static constexpr auto unused_share_lifetime = AK::Duration::from_seconds(120);
static constexpr size_t maximum_shares = 16;

struct Share {
    CURLSH* handle { nullptr };
    size_t users { 0 };
    MonotonicTime last_used;
};

static HashMap<String, Share>& shares()
{
    static HashMap<String, Share> s_shares;
    return s_shares;
}

static void drop_unused_shares(MonotonicTime unused_since)
{
    Vector<String> dropped;
    for (auto& [key, share] : shares()) {
        if (share.users == 0 && share.last_used <= unused_since)
            dropped.append(key);
    }
    for (auto const& key : dropped)
        curl_share_cleanup(shares().take(key)->handle);
}

static void schedule_cleanup()
{
    static RefPtr<Core::Timer> s_timer;
    if (!s_timer) {
        s_timer = Core::Timer::create_repeating(AK::Duration::from_milliseconds(unused_share_lifetime.to_milliseconds() / 2), [] {
            drop_unused_shares(MonotonicTime::now_coarse() - unused_share_lifetime);
            if (shares().is_empty())
                s_timer->stop();
        });
    }
    if (!s_timer->is_active())
        s_timer->start();
}

static Optional<String> partition_of(HTTP::NetworkIsolationKey const& key)
{
    if (key.top_level_site.is_empty())
        return {};
    auto top_level_site = key.top_level_site.to_utf8();
    return MUST(String::formatted("{}|{}", top_level_site, key.has_cross_site_ancestor ? 1 : 0));
}

void* acquire_connection_share(HTTP::NetworkIsolationKey const& key)
{
    auto partition = partition_of(key);
    if (!partition.has_value())
        return nullptr;

    auto now = MonotonicTime::now_coarse();
    if (auto share = shares().get(*partition); share.has_value()) {
        ++share->users;
        share->last_used = now;
        return share->handle;
    }

    if (shares().size() >= maximum_shares) {
        drop_unused_shares(now);
        if (shares().size() >= maximum_shares)
            return nullptr;
    }

    // RequestServer runs curl on its event loop thread only, so the share needs no lock callbacks.
    auto* handle = curl_share_init();
    if (!handle)
        return nullptr;
    if (curl_share_setopt(handle, CURLSHOPT_SHARE, CURL_LOCK_DATA_CONNECT) != CURLSHE_OK
        || curl_share_setopt(handle, CURLSHOPT_SHARE, CURL_LOCK_DATA_SSL_SESSION) != CURLSHE_OK) {
        curl_share_cleanup(handle);
        return nullptr;
    }
    shares().set(partition.release_value(), { .handle = handle, .users = 1, .last_used = now });
    schedule_cleanup();
    return handle;
}

void release_connection_share(void* handle)
{
    if (!handle)
        return;
    for (auto& [key, share] : shares()) {
        if (share.handle != handle)
            continue;
        VERIFY(share.users > 0);
        --share.users;
        share.last_used = MonotonicTime::now_coarse();
        return;
    }
    VERIFY_NOT_REACHED();
}

}
