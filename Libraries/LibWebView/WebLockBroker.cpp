/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibWebView/WebLockBroker.h>

namespace WebView {

WebLockBroker& WebLockBroker::the()
{
    static WebLockBroker broker;
    return broker;
}

String WebLockBroker::bucket_for(u64 session_id, bool is_private, String const& storage_key)
{
    return MUST(String::formatted("{}|{}|{}", session_id, is_private ? 'p' : 'n', storage_key));
}

void WebLockBroker::notify(void const* connection, Event event, u64 request_id)
{
    if (auto agent = m_agents.get(connection); agent.has_value())
        (*agent)(event, request_id);
}

// https://w3c.github.io/web-locks/#grantable
bool WebLockBroker::is_grantable(LockManager const& manager, Request const& request) const
{
    // 4. Let queue be the result of getting the lock request queue from queueMap for name.
    auto queue = manager.lock_request_queue_map.get(request.name);

    // 7. If queue is not empty and request is not the first item in queue, then return false.
    if (queue.has_value() && !queue->is_empty()) {
        auto const& first = queue->first();
        if (first.connection != request.connection || first.id != request.id)
            return false;
    }

    for (auto const& lock : manager.held_lock_set) {
        if (lock.name != request.name)
            continue;
        // 8. If mode is "exclusive", then return true if no lock in held has name equal to name, and false otherwise.
        // 9. Otherwise, mode is "shared"; return true if no lock in held has mode "exclusive" and has name equal to
        //    name, and false otherwise.
        if (request.exclusive || lock.exclusive)
            return false;
    }
    return true;
}

// https://w3c.github.io/web-locks/#request-a-lock
void WebLockBroker::request_lock(String bucket, Agent agent, u64 request_id, String client_id, Utf16String name, bool exclusive, bool if_available, bool steal)
{
    m_agents.set(agent.connection, move(agent.notify));
    auto& manager = m_lock_managers.ensure(bucket);
    Request request { agent.connection, request_id, move(client_id), name, exclusive };

    // 2. Let queue be the result of getting the lock request queue from queueMap for name.
    auto& queue = manager.lock_request_queue_map.ensure(name);

    // 4. If steal is true, then run these steps:
    if (steal) {
        // 1. For each lock of held: If lock's name is name, then remove lock from held and reject lock's released
        //    promise with an "AbortError" DOMException.
        Vector<Request> stolen;
        manager.held_lock_set.remove_all_matching([&](auto const& lock) {
            if (lock.name != name)
                return false;
            stolen.append(lock);
            return true;
        });
        for (auto const& lock : stolen)
            notify(lock.connection, Event::Stolen, lock.id);

        // 2. Prepend request in queue.
        queue.prepend(move(request));
    }
    // 5. Otherwise, run these steps:
    else {
        // 1. If ifAvailable is true and request is not grantable, then the callback is invoked with null.
        if (if_available && !is_grantable(manager, request)) {
            notify(request.connection, Event::NotAvailable, request.id);
            if (queue.is_empty())
                manager.lock_request_queue_map.remove(name);
            return;
        }

        // 2. Enqueue request in queue.
        queue.append(move(request));
    }

    // 6. Process the lock request queue queue.
    process_lock_request_queue(manager, name);
}

// https://w3c.github.io/web-locks/#process-the-lock-request-queue
void WebLockBroker::process_lock_request_queue(LockManager& manager, Utf16String const& name)
{
    auto queue = manager.lock_request_queue_map.get(name);
    if (!queue.has_value())
        return;

    // 2. For each request of queue:
    while (!queue->is_empty()) {
        // 1. If request is not grantable, then return.
        if (!is_grantable(manager, queue->first()))
            return;

        // 2. Remove request from queue.
        auto request = queue->take_first();

        // 12-13. Let lock be a new lock and append it to manager's held lock set.
        manager.held_lock_set.append(request);

        // 14. The agent invokes the callback with a new Lock object.
        notify(request.connection, Event::Granted, request.id);
    }

    // NB: An empty queue is the same as none, and keeping it would only grow the map with every name ever used.
    manager.lock_request_queue_map.remove(name);
}

// https://w3c.github.io/web-locks/#release-the-lock
void WebLockBroker::release_lock(void const* connection, u64 request_id)
{
    for (auto& [bucket, manager] : m_lock_managers) {
        auto index = manager.held_lock_set.find_first_index_if([&](auto const& lock) {
            return lock.connection == connection && lock.id == request_id;
        });
        if (!index.has_value())
            continue;

        // 6. Remove lock from the manager's held lock set.
        auto name = manager.held_lock_set.take(*index).name;

        // 7. Process the lock request queue queue.
        process_lock_request_queue(manager, name);
        if (manager.held_lock_set.is_empty() && manager.lock_request_queue_map.is_empty())
            m_lock_managers.remove(bucket);
        return;
    }
}

// https://w3c.github.io/web-locks/#abort-the-request
void WebLockBroker::abort_request(void const* connection, u64 request_id)
{
    for (auto& [bucket, manager] : m_lock_managers) {
        for (auto& [name, queue] : manager.lock_request_queue_map) {
            auto index = queue.find_first_index_if([&](auto const& request) {
                return request.connection == connection && request.id == request_id;
            });
            if (!index.has_value())
                continue;

            // 6. Remove request from queue.
            queue.remove(*index);

            // 7. Process the lock request queue queue.
            auto queue_name = name;
            process_lock_request_queue(manager, queue_name);
            if (manager.held_lock_set.is_empty() && manager.lock_request_queue_map.is_empty())
                m_lock_managers.remove(bucket);
            return;
        }
    }
}

// https://w3c.github.io/web-locks/#snapshot-the-lock-state
WebLockBroker::Snapshot WebLockBroker::snapshot_lock_state(String const& bucket) const
{
    Snapshot snapshot;
    auto manager = m_lock_managers.get(bucket);
    if (!manager.has_value())
        return snapshot;

    // 3. For each queue of manager's lock request queue map's values: for each request of queue, append it to pending.
    for (auto const& [name, queue] : manager->lock_request_queue_map) {
        for (auto const& request : queue)
            snapshot.pending.append({ request.name, request.exclusive, request.client_id });
    }

    // 5. For each lock of manager's held lock set, append it to held.
    for (auto const& lock : manager->held_lock_set)
        snapshot.held.append({ lock.name, lock.exclusive, lock.client_id });
    return snapshot;
}

template<typename Matches>
void WebLockBroker::forget_matching(Matches matches)
{
    Vector<String> emptied_buckets;
    for (auto& [bucket, manager] : m_lock_managers) {
        Vector<Utf16String> affected_names;
        manager.held_lock_set.remove_all_matching([&](auto const& lock) {
            if (!matches(lock))
                return false;
            affected_names.append(lock.name);
            return true;
        });
        for (auto& [name, queue] : manager.lock_request_queue_map) {
            if (queue.remove_all_matching(matches))
                affected_names.append(name);
        }

        // NB: A queue whose first requests went away may now grant the ones behind them, as releasing does.
        for (auto const& name : affected_names)
            process_lock_request_queue(manager, name);
        if (manager.held_lock_set.is_empty() && manager.lock_request_queue_map.is_empty())
            emptied_buckets.append(bucket);
    }
    for (auto const& bucket : emptied_buckets)
        m_lock_managers.remove(bucket);
}

void WebLockBroker::forget_client(void const* connection, String const& client_id)
{
    forget_matching([&](Request const& request) {
        return request.connection == connection && request.client_id == client_id;
    });
}

void WebLockBroker::forget_connection(void const* connection)
{
    if (!m_agents.remove(connection))
        return;
    forget_matching([&](Request const& request) {
        return request.connection == connection;
    });
}

}
