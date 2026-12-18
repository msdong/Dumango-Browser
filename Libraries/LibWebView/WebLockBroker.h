/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Function.h>
#include <AK/HashMap.h>
#include <AK/String.h>
#include <AK/Utf16String.h>
#include <AK/Vector.h>
#include <LibWebView/Export.h>

namespace WebView {

// https://w3c.github.io/web-locks/#lock-managers
// A lock manager belongs to the storage bucket of a storage key, which every window, dedicated worker and shared worker
// of that key shares, whichever process runs it. So the lock request queues and held locks live here, in the UI process,
// and the agents only ask for, are told about, and give back their locks.
class WEBVIEW_API WebLockBroker {
public:
    static WebLockBroker& the();

    enum class Event : u8 {
        Granted,
        NotAvailable,
        Stolen,
    };

    // An agent's connection, which names its requests by numbers of its own and is told what becomes of them.
    struct Agent {
        void const* connection { nullptr };
        Function<void(Event, u64 request_id)> notify;
    };

    struct LockInfo {
        Utf16String name;
        bool exclusive { true };
        String client_id;
    };
    struct Snapshot {
        Vector<LockInfo> held;
        Vector<LockInfo> pending;
    };

    // https://w3c.github.io/web-locks/#request-a-lock, steps 3 and on, which run on the lock task queue.
    void request_lock(String bucket, Agent, u64 request_id, String client_id, Utf16String name, bool exclusive, bool if_available, bool steal);

    // A granted lock whose callback's promise settled, or whose request the agent aborted after it was granted.
    void release_lock(void const* connection, u64 request_id);

    // https://w3c.github.io/web-locks/#abort-the-request
    void abort_request(void const* connection, u64 request_id);

    // https://w3c.github.io/web-locks/#snapshot-the-lock-state
    Snapshot snapshot_lock_state(String const& bucket) const;

    // A document that unloads, a worker that closes or a process that goes away holds no locks and waits for none.
    void forget_client(void const* connection, String const& client_id);
    void forget_connection(void const* connection);

    static String bucket_for(u64 session_id, bool is_private, String const& storage_key);

private:
    struct Request {
        void const* connection { nullptr };
        u64 id { 0 };
        String client_id;
        Utf16String name;
        bool exclusive { true };
    };
    struct LockManager {
        HashMap<Utf16String, Vector<Request>> lock_request_queue_map;
        Vector<Request> held_lock_set;
    };

    bool is_grantable(LockManager const&, Request const&) const;
    void process_lock_request_queue(LockManager&, Utf16String const& name);
    void notify(void const* connection, Event, u64 request_id);
    template<typename Matches>
    void forget_matching(Matches);

    HashMap<String, LockManager> m_lock_managers;
    HashMap<void const*, Function<void(Event, u64)>> m_agents;
};

}
