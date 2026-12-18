/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibJS/HostClassBuilder.h>
#include <LibJS/Runtime/Realm.h>
#include <LibJS/Runtime/VM.h>
#include <LibWeb/Bindings/PrincipalHostDefined.h>
#include <LibWeb/HTML/Scripting/Environments.h>
#include <LibWeb/Page/Page.h>
#include <LibWeb/WebLocks/LockManager.h>
#include <LibWeb/WebLocks/RemoteLocks.h>

namespace Web::WebLocks {

extern "C" {
bool web_rust_web_locks_deliver(JSVM*, u8 event, u64 request_id);
bool web_rust_web_locks_forget_all(JSVM*, void* manager);

void web_locks_send_request(JS::Realm*, u64 request_id, FlatPtr name, bool exclusive, bool if_available, bool steal);
void web_locks_send_release(JS::Realm*, u64 request_id);
void web_locks_send_abort(JS::Realm*, u64 request_id);
void web_locks_query(JS::Realm*, void* ctx, void (*on_lock)(void*, bool held, FlatPtr name, bool exclusive, ReadonlyBytes client_id));
}

static Page& page_of(JS::Realm& realm)
{
    return Bindings::principal_host_defined_page(realm);
}

void web_locks_send_request(JS::Realm* realm, u64 request_id, FlatPtr name, bool exclusive, bool if_available, bool steal)
{
    auto lock_name = Utf16String::from_raw(name);
    page_of(*realm).client().page_did_request_web_lock(HTML::principal_realm_settings_object(*realm).id, request_id, lock_name, exclusive, if_available, steal);
}

void web_locks_send_release(JS::Realm* realm, u64 request_id)
{
    page_of(*realm).client().page_did_release_web_lock(request_id);
}

void web_locks_send_abort(JS::Realm* realm, u64 request_id)
{
    page_of(*realm).client().page_did_abort_web_lock_request(request_id);
}

void web_locks_query(JS::Realm* realm, void* ctx, void (*on_lock)(void*, bool held, FlatPtr name, bool exclusive, ReadonlyBytes client_id))
{
    auto snapshot = page_of(*realm).client().page_did_query_web_locks(HTML::principal_realm_settings_object(*realm).id);
    auto report = [&](bool held, Vector<Utf16String>& names, Vector<bool> const& exclusive, Vector<String> const& client_ids) {
        if (names.size() != exclusive.size() || names.size() != client_ids.size())
            return;
        for (size_t i = 0; i < names.size(); ++i)
            on_lock(ctx, held, move(names[i]).into_raw(), exclusive[i], client_ids[i].bytes());
    };
    report(true, snapshot.held_names, snapshot.held_exclusive, snapshot.held_client_ids);
    report(false, snapshot.pending_names, snapshot.pending_exclusive, snapshot.pending_client_ids);
}

bool deliver_lock_event(LockEvent event, u64 request_id)
{
    return web_rust_web_locks_deliver(JS::HostABI::vm_to_abi(JS::VM::the()), to_underlying(event), request_id);
}

bool forget_locks_of_environment(HTML::EnvironmentSettingsObject& environment)
{
    auto manager = environment.lock_manager_if_created();
    if (!manager)
        return false;
    if (!web_rust_web_locks_forget_all(JS::HostABI::vm_to_abi(environment.realm().vm()), manager.ptr()))
        return false;
    page_of(environment.realm()).client().page_did_release_web_locks_of_environment(environment.id);
    return true;
}

}
