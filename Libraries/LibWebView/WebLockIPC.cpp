/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibWebView/CanonicalEnvironmentSettingsObject.h>
#include <LibWebView/WebContentClient.h>
#include <LibWebView/WebLockBroker.h>
#include <LibWebView/WebWorkerClient.h>

namespace WebView {

// https://w3c.github.io/web-locks/#obtain-a-lock-manager
// The lock manager of an environment is that of its storage bucket. An environment that has no storage key, such as one
// with an opaque origin, has none, and its requests fail with a "SecurityError".
// AD-HOC: Local files are kept apart for each process, as Firefox keeps each file apart, so that one file cannot wait for
//         or see the locks of unrelated files opened in other tabs.
static Optional<String> bucket_of(Optional<CanonicalEnvironmentSettingsObject const&> environment, u64 session_id, IsPrivate is_private, u64 process_child_id)
{
    if (!environment.has_value())
        return {};
    auto storage_key = obtain_a_storage_key(*environment);
    if (!storage_key.has_value())
        return {};
    auto key = storage_key->to_string();
    if (storage_key->origin.is_file_origin())
        key = MUST(String::formatted("{}#{}", key, process_child_id));
    return WebLockBroker::bucket_for(session_id, is_private == IsPrivate::Yes, key);
}

template<typename Response>
static Response response_from_snapshot(WebLockBroker::Snapshot snapshot)
{
    Vector<Utf16String> held_names, pending_names;
    Vector<bool> held_exclusive, pending_exclusive;
    Vector<String> held_client_ids, pending_client_ids;
    for (auto& lock : snapshot.held) {
        held_names.append(move(lock.name));
        held_exclusive.append(lock.exclusive);
        held_client_ids.append(move(lock.client_id));
    }
    for (auto& request : snapshot.pending) {
        pending_names.append(move(request.name));
        pending_exclusive.append(request.exclusive);
        pending_client_ids.append(move(request.client_id));
    }
    return Response { move(held_names), move(held_exclusive), move(held_client_ids), move(pending_names), move(pending_exclusive), move(pending_client_ids) };
}

template<typename Client>
static WebLockBroker::Agent agent_for(Client& client)
{
    // NB: The broker forgets a connection before it goes away, so the agent never outlives it.
    return {
        .connection = &client,
        .notify = [&client](WebLockBroker::Event event, u64 request_id) {
            switch (event) {
            case WebLockBroker::Event::Granted:
                client.async_web_lock_granted(request_id);
                break;
            case WebLockBroker::Event::NotAvailable:
                client.async_web_lock_not_available(request_id);
                break;
            case WebLockBroker::Event::Stolen:
                client.async_web_lock_stolen(request_id);
                break;
            }
        },
    };
}

void WebContentClient::did_request_web_lock(Web::PageId, Web::HTML::EnvironmentId environment_id, u64 request_id, Utf16String name, bool exclusive, bool if_available, bool steal)
{
    auto bucket = bucket_of(hosted_environment(environment_id), session().id(), is_private(), child_id());
    if (!bucket.has_value()) {
        async_web_lock_request_failed(request_id);
        return;
    }
    WebLockBroker::the().request_lock(bucket.release_value(), agent_for(*this), request_id, environment_id.to_string(), move(name), exclusive, if_available, steal);
}

void WebContentClient::did_release_web_lock(u64 request_id)
{
    WebLockBroker::the().release_lock(this, request_id);
}

void WebContentClient::did_abort_web_lock_request(u64 request_id)
{
    WebLockBroker::the().abort_request(this, request_id);
}

void WebContentClient::did_release_web_locks_of_environment(Web::HTML::EnvironmentId environment_id)
{
    WebLockBroker::the().forget_client(this, environment_id.to_string());
}

Messages::WebContentClient::DidQueryWebLocksResponse WebContentClient::did_query_web_locks(Web::PageId, Web::HTML::EnvironmentId environment_id)
{
    auto bucket = bucket_of(hosted_environment(environment_id), session().id(), is_private(), child_id());
    if (!bucket.has_value())
        return response_from_snapshot<Messages::WebContentClient::DidQueryWebLocksResponse>({});
    return response_from_snapshot<Messages::WebContentClient::DidQueryWebLocksResponse>(WebLockBroker::the().snapshot_lock_state(*bucket));
}

void WebWorkerClient::did_request_web_lock(Web::HTML::EnvironmentId environment_id, u64 request_id, Utf16String name, bool exclusive, bool if_available, bool steal)
{
    auto session = this->session();
    auto bucket = session ? bucket_of(hosted_environment(environment_id), session->id(), is_private(), child_id()) : Optional<String> {};
    if (!bucket.has_value()) {
        async_web_lock_request_failed(request_id);
        return;
    }
    WebLockBroker::the().request_lock(bucket.release_value(), agent_for(*this), request_id, environment_id.to_string(), move(name), exclusive, if_available, steal);
}

void WebWorkerClient::did_release_web_lock(u64 request_id)
{
    WebLockBroker::the().release_lock(this, request_id);
}

void WebWorkerClient::did_abort_web_lock_request(u64 request_id)
{
    WebLockBroker::the().abort_request(this, request_id);
}

void WebWorkerClient::did_release_web_locks_of_environment(Web::HTML::EnvironmentId environment_id)
{
    WebLockBroker::the().forget_client(this, environment_id.to_string());
}

Messages::WebWorkerClient::DidQueryWebLocksResponse WebWorkerClient::did_query_web_locks(Web::HTML::EnvironmentId environment_id)
{
    auto session = this->session();
    auto bucket = session ? bucket_of(hosted_environment(environment_id), session->id(), is_private(), child_id()) : Optional<String> {};
    if (!bucket.has_value())
        return response_from_snapshot<Messages::WebWorkerClient::DidQueryWebLocksResponse>({});
    return response_from_snapshot<Messages::WebWorkerClient::DidQueryWebLocksResponse>(WebLockBroker::the().snapshot_lock_state(*bucket));
}

}
