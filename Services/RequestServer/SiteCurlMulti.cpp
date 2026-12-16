/*
 * Copyright (c) 2026, Goozerin
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/HashMap.h>
#include <AK/NonnullOwnPtr.h>
#include <AK/Time.h>
#include <LibCore/Notifier.h>
#include <LibCore/Timer.h>
#include <LibHTTP/NetworkIsolationKey.h>
#include <RequestServer/CURL.h>
#include <RequestServer/ConnectionFromClient.h>
#include <RequestServer/Request.h>
#include <RequestServer/SiteCurlMulti.h>

namespace RequestServer {

// curl closes connections that sat idle for two minutes; a partition nobody used for that long is dropped with them.
static constexpr auto unused_multi_lifetime = AK::Duration::from_seconds(120);
static constexpr size_t maximum_multis = 16;

// Six connections to a server for each client using the multi, as each client had with a multi of its own. A fixed
// six for the whole partition, as in other browsers, lets a few tabs of one site holding long-lived HTTP/1.1
// responses (EventSource, long polling) stall every other request of that site to the server.
static constexpr long host_connections_per_client = 6;

// Without a limit of its own, curl sizes the pool at twice the transfers running right now and closes idle
// connections beyond that once they are a second old, so a page that has finished loading would lose the connections
// the next navigation wants to use again. curl still closes them after two idle minutes.
static constexpr long maximum_idle_connections = 32;

struct SiteMulti {
    AK_ALLOC_WITH_KMALLOC

    CURLM* handle { nullptr };
    RefPtr<Core::Timer> timer;
    Optional<MonotonicTime> timer_due_at;
    HashMap<int, NonnullRefPtr<Core::Notifier>> read_notifiers;
    HashMap<int, NonnullRefPtr<Core::Notifier>> write_notifiers;
    size_t users { 0 };
    // The requests in the multi for each client.
    HashMap<int, size_t> users_by_client;
    MonotonicTime last_used;
    // While curl or a completed transfer runs from one of this multi's callbacks, it must not be dropped.
    bool running_callback { false };
};

// Never destroyed: the notifiers and timers must not outlive the event loop at exit.
static HashMap<String, NonnullOwnPtr<SiteMulti>>& multis()
{
    static auto* s_multis = new HashMap<String, NonnullOwnPtr<SiteMulti>>;
    return *s_multis;
}

void SiteCurlMulti::run_socket_action(void* site_multi, int sockfd, int select_flags)
{
    auto& multi = *static_cast<SiteMulti*>(site_multi);
    auto was_running_callback = exchange(multi.running_callback, true);
    auto result = curl_multi_socket_action(multi.handle, sockfd, select_flags, nullptr);
    VERIFY(result == CURLM_OK);

    int messages_in_queue = 0;
    while (auto* message = curl_multi_info_read(multi.handle, &messages_in_queue)) {
        if (message->msg != CURLMSG_DONE)
            continue;

        // Only fetches join these multis, never websockets, TURN streams or AIA fetches, so no pointer is tagged.
        void* application_private = nullptr;
        auto info_result = curl_easy_getinfo(message->easy_handle, CURLINFO_PRIVATE, &application_private);
        VERIFY(info_result == CURLE_OK);
        VERIFY(application_private);
        static_cast<Request*>(application_private)->notify_fetch_complete_in_site_multi({}, message->data.result);
    }
    multi.running_callback = was_running_callback;
}

static int on_socket(CURL*, int sockfd, int what, void* user_data, void*)
{
    auto& multi = *static_cast<SiteMulti*>(user_data);

    if (what == CURL_POLL_REMOVE) {
        multi.read_notifiers.remove(sockfd);
        multi.write_notifiers.remove(sockfd);
        return 0;
    }

    auto update_notifier = [&](auto& notifiers, Core::NotificationType type, int poll_flag, int select_flag) {
        if (!(what & poll_flag)) {
            if (auto notifier = notifiers.get(sockfd); notifier.has_value())
                notifier.value()->set_enabled(false);
            return;
        }
        auto& notifier = notifiers.ensure(sockfd, [&] {
            auto notifier = Core::Notifier::construct(sockfd, type);
            notifier->on_activation = [&multi, sockfd, select_flag] {
                note_event_tick("curl-socket-ready"sv);
                SiteCurlMulti::run_socket_action(&multi, sockfd, select_flag);
            };
            return notifier;
        });
        notifier->set_enabled(true);
    };
    update_notifier(multi.read_notifiers, Core::NotificationType::Read, CURL_POLL_IN, CURL_CSELECT_IN);
    update_notifier(multi.write_notifiers, Core::NotificationType::Write, CURL_POLL_OUT, CURL_CSELECT_OUT);
    return 0;
}

// https://curl.se/libcurl/c/CURLMOPT_TIMERFUNCTION.html: install a single non-repeating timer, replace it on every
// call, delete it for -1, and never call into curl from here.
static int on_timeout(CURLM*, long timeout_ms, void* user_data)
{
    auto& multi = *static_cast<SiteMulti*>(user_data);
    if (timeout_ms < 0) {
        multi.timer->stop();
        multi.timer_due_at = {};
        return 0;
    }
    multi.timer_due_at = MonotonicTime::now() + AK::Duration::from_milliseconds(timeout_ms);
    multi.timer->restart(AK::Duration::from_milliseconds(timeout_ms));
    return 0;
}

static ErrorOr<NonnullOwnPtr<SiteMulti>> create_multi()
{
    auto multi = make<SiteMulti>();
    multi->handle = curl_multi_init();
    if (!multi->handle)
        return Error::from_string_literal("curl_multi_init failed");

    auto* raw_multi = multi.ptr();
    multi->timer = Core::Timer::create_single_shot(AK::Duration::zero(), [raw_multi] {
        auto now = MonotonicTime::now();
        if (raw_multi->timer_due_at.has_value() && now < *raw_multi->timer_due_at) {
            raw_multi->timer->restart(*raw_multi->timer_due_at - now);
            return;
        }
        raw_multi->timer_due_at = {};
        note_event_tick("curl-timer-fired"sv);
        // NB: CURL_SOCKET_TIMEOUT is a SOCKET on Windows; as an int it is -1, which curl widens back to it.
        SiteCurlMulti::run_socket_action(raw_multi, static_cast<int>(CURL_SOCKET_TIMEOUT), 0);
    });

    bool ok = curl_multi_setopt(multi->handle, CURLMOPT_SOCKETFUNCTION, &on_socket) == CURLM_OK
        && curl_multi_setopt(multi->handle, CURLMOPT_SOCKETDATA, raw_multi) == CURLM_OK
        && curl_multi_setopt(multi->handle, CURLMOPT_TIMERFUNCTION, &on_timeout) == CURLM_OK
        && curl_multi_setopt(multi->handle, CURLMOPT_TIMERDATA, raw_multi) == CURLM_OK
        && curl_multi_setopt(multi->handle, CURLMOPT_MAXCONNECTS, maximum_idle_connections) == CURLM_OK;
    if (!ok) {
        curl_multi_cleanup(multi->handle);
        return Error::from_string_literal("curl_multi_setopt failed");
    }
    return multi;
}

static void drop_unused_multis(MonotonicTime unused_since)
{
    Vector<String> dropped;
    for (auto& [key, multi] : multis()) {
        if (multi->users == 0 && !multi->running_callback && multi->last_used <= unused_since)
            dropped.append(key);
    }
    for (auto const& key : dropped) {
        // curl reports the sockets it closes to on_socket, so the multi must still exist during the cleanup.
        auto multi = multis().take(key).release_value();
        multi->timer->stop();
        curl_multi_cleanup(multi->handle);
    }
}

static void schedule_cleanup()
{
    static RefPtr<Core::Timer> s_timer;
    if (!s_timer) {
        s_timer = Core::Timer::create_repeating(AK::Duration::from_milliseconds(unused_multi_lifetime.to_milliseconds() / 2), [] {
            drop_unused_multis(MonotonicTime::now_coarse() - unused_multi_lifetime);
            if (multis().is_empty())
                s_timer->stop();
        });
        // Never destroyed, like the multis.
        s_timer->ref();
    }
    if (!s_timer->is_active())
        s_timer->start();
}

static Optional<String> partition_of(HTTP::NetworkIsolationKey const& key, IsPrivate is_private)
{
    if (key.top_level_site.is_empty())
        return {};
    return MUST(String::formatted("{}|{}|{}", key.top_level_site, key.has_cross_site_ancestor ? 1 : 0, is_private == IsPrivate::Yes ? 1 : 0));
}

static void add_user(SiteMulti& multi, int client_id, MonotonicTime now)
{
    ++multi.users;
    multi.last_used = now;
    auto& requests = multi.users_by_client.ensure(client_id, [] { return 0; });
    if (requests++ == 0)
        curl_multi_setopt(multi.handle, CURLMOPT_MAX_HOST_CONNECTIONS, host_connections_per_client * static_cast<long>(multi.users_by_client.size()));
}

static void remove_user(SiteMulti& multi, int client_id)
{
    VERIFY(multi.users > 0);
    --multi.users;
    multi.last_used = MonotonicTime::now_coarse();
    auto requests = multi.users_by_client.get(client_id);
    VERIFY(requests.has_value() && *requests > 0);
    if (*requests > 1) {
        multi.users_by_client.set(client_id, *requests - 1);
        return;
    }
    multi.users_by_client.remove(client_id);
    auto clients = max<long>(1, static_cast<long>(multi.users_by_client.size()));
    curl_multi_setopt(multi.handle, CURLMOPT_MAX_HOST_CONNECTIONS, host_connections_per_client * clients);
}

void* SiteCurlMulti::acquire(HTTP::NetworkIsolationKey const& key, IsPrivate is_private, int client_id)
{
    auto partition = partition_of(key, is_private);
    if (!partition.has_value())
        return nullptr;

    auto now = MonotonicTime::now_coarse();
    if (auto multi = multis().get(*partition); multi.has_value()) {
        add_user(**multi, client_id, now);
        return (*multi)->handle;
    }

    if (multis().size() >= maximum_multis) {
        drop_unused_multis(now);
        if (multis().size() >= maximum_multis)
            return nullptr;
    }

    auto multi = create_multi();
    if (multi.is_error())
        return nullptr;
    auto* handle = multi.value()->handle;
    add_user(*multi.value(), client_id, now);
    multis().set(partition.release_value(), multi.release_value());
    schedule_cleanup();
    return handle;
}

void SiteCurlMulti::release(void* handle, int client_id)
{
    for (auto& [key, multi] : multis()) {
        if (multi->handle != handle)
            continue;
        remove_user(*multi, client_id);
        return;
    }
    VERIFY_NOT_REACHED();
}

}
