/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <AK/JsonValue.h>
#include <AK/ScopeGuard.h>
#include <LibGC/Heap.h>
#include <LibGC/Weak.h>
#include <LibJS/HostClassBuilder.h>
#include <LibJS/Runtime/Realm.h>
#include <LibWeb/Bindings/MainThreadVM.h>
#include <LibWeb/Bindings/RustInterface.h>
#include <LibWeb/IndexedDB/IDBFactory.h>
#include <LibWeb/Bindings/Wrappable.h>
#include <LibWeb/Bindings/WrapperWorld.h>
#include <LibWeb/DOM/Document.h>
#include <LibWeb/HTML/EventLoop/EventLoop.h>
#include <LibWeb/HTML/Scripting/Environments.h>
#include <LibWeb/HTML/Window.h>
#include <LibWeb/Page/Page.h>
#include <LibWeb/Platform/EventLoopPlugin.h>
#include <LibWeb/Platform/Timer.h>
#include <LibWeb/ServiceWorker/CacheStorageClient.h>
#include <LibWeb/WebIDL/DOMException.h>
#include <LibWebCommon/IndexedDB/TransactionChanges.h>

// What the Rust implementation of IndexedDB asks of LibWeb's C++ code, declared on the Rust side in
// Libraries/LibWeb/Bindings/Rust/src/indexed_db/cpp.rs.

using namespace Web;

extern "C" {

void web_rust_indexed_db_check_pending_connection_wait(JSVM*, void* database);

void* web_indexed_db_create_dom_exception(ReadonlyBytes name, FlatPtr message);
void* web_indexed_db_dom_exception_from_value(JSValue);
JSObject* web_indexed_db_wrap_dom_exception(void* realm, void* exception);
void web_indexed_db_queue_a_database_task(void* cell, void (*steps)(JSVM*, void*));
void web_indexed_db_run_in_parallel(void* cell, void (*steps)(JSVM*, void*));
void* web_indexed_db_current_event_loop();
void web_indexed_db_enqueue_check_pending_connection_wait(void* database);
bool web_indexed_db_devtools_client_is_active(void* realm);
IndexedDB::TransactionChanges* web_indexed_db_create_transaction_changes();
void web_indexed_db_append_transaction_change(IndexedDB::TransactionChanges*, u8 kind, FlatPtr database_name, FlatPtr object_store_name, JsonValue* key);
void web_indexed_db_notify_devtools(void* realm, IndexedDB::TransactionChanges*);
JsonValue* web_indexed_db_json_number(double);
JsonValue* web_indexed_db_json_string(FlatPtr);
JsonValue* web_indexed_db_json_binary(ReadonlyBytes);
JsonValue* web_indexed_db_json_null();
JsonValue* web_indexed_db_json_array();
void web_indexed_db_json_array_append(JsonValue* array, JsonValue* value);
void web_indexed_db_load_persisted_databases(void* environment, FlatPtr key, void* ctx, void (*on_database)(void*, FlatPtr name, FlatPtr value));
void web_indexed_db_store_persisted_database(FlatPtr key, FlatPtr name, FlatPtr value);
void web_indexed_db_schedule_storing_databases();
void web_rust_indexed_db_store_changed_databases(JSVM*);
}

void* web_indexed_db_create_dom_exception(ReadonlyBytes name, FlatPtr message)
{
    return WebIDL::DOMException::create(FlyString::from_utf8_without_validation(name), Utf16String::from_raw(message)).ptr();
}

void* web_indexed_db_dom_exception_from_value(JSValue raw_value)
{
    auto value = JS::HostABI::value_from_abi(raw_value);
    if (!value.is_object())
        return nullptr;
    return Bindings::impl_from<WebIDL::DOMException>(&value.as_object());
}

JSObject* web_indexed_db_wrap_dom_exception(void* realm, void* exception)
{
    auto& js_realm = *static_cast<JS::Realm*>(realm);
    auto& dom_exception = *static_cast<WebIDL::DOMException*>(exception);
    return JS::HostABI::object_to_abi(Bindings::wrap(Bindings::host_defined_wrapper_world(js_realm), js_realm, GC::Ref { dom_exception }).ptr());
}

// https://w3c.github.io/IndexedDB/#queue-a-database-task
void web_indexed_db_queue_a_database_task(void* cell, void (*steps)(JSVM*, void*))
{
    GC::Ref<GC::Cell> function = *static_cast<GC::Cell*>(cell);
    // NB: The task's captures, which the collector traces, keep the function alive until the steps run.
    HTML::queue_a_task(HTML::Task::Source::DatabaseAccess, nullptr, nullptr, GC::create_function(GC::Heap::the(), GC::captures(function, steps), [](auto& function, auto& steps) {
        steps(JS::HostABI::vm_to_abi(JS::VM::the()), function.ptr());
    }));
}

void web_indexed_db_run_in_parallel(void* cell, void (*steps)(JSVM*, void*))
{
    GC::Ref<GC::Cell> function = *static_cast<GC::Cell*>(cell);
    // NB: The function's captures, which the collector traces, keep the cell alive until the steps run.
    Platform::EventLoopPlugin::the().deferred_invoke(GC::create_function(GC::Heap::the(), GC::captures(function, steps), [](auto& function, auto& steps) {
        steps(JS::HostABI::vm_to_abi(JS::VM::the()), function.ptr());
    }));
}

void* web_indexed_db_current_event_loop()
{
    return &HTML::current_event_loop();
}

void web_indexed_db_enqueue_check_pending_connection_wait(void* database)
{
    GC::Heap::the().enqueue_post_gc_task([database = GC::Weak<GC::Cell>(*static_cast<GC::Cell*>(database))] {
        if (!database)
            return;
        web_rust_indexed_db_check_pending_connection_wait(JS::HostABI::vm_to_abi(JS::VM::the()), database.ptr().ptr());
    });
}

static GC::Ptr<DOM::Document> responsible_document(void* realm)
{
    auto& js_realm = *static_cast<JS::Realm*>(realm);
    return HTML::relevant_settings_object(js_realm.global_object()).responsible_document();
}

bool web_indexed_db_devtools_client_is_active(void* realm)
{
    auto document = responsible_document(realm);
    return document && document->page().client().has_active_devtools_client();
}

IndexedDB::TransactionChanges* web_indexed_db_create_transaction_changes()
{
    return new IndexedDB::TransactionChanges;
}

void web_indexed_db_append_transaction_change(IndexedDB::TransactionChanges* changes, u8 kind, FlatPtr database_name, FlatPtr object_store_name, JsonValue* key)
{
    IndexedDB::TransactionChange change { Utf16String::from_raw(database_name), Utf16String::from_raw(object_store_name) };
    if (key) {
        change.key = move(*key);
        delete key;
    }
    switch (kind) {
    case 0:
        changes->added.append(move(change));
        break;
    case 1:
        changes->changed.append(move(change));
        break;
    case 2:
        changes->deleted.append(move(change));
        break;
    default:
        VERIFY_NOT_REACHED();
    }
}

void web_indexed_db_notify_devtools(void* realm, IndexedDB::TransactionChanges* changes)
{
    ScopeGuard delete_changes = [&] { delete changes; };
    auto document = responsible_document(realm);
    if (!document)
        return;
    document->page().client().page_did_update_indexed_database(document->url().serialize(), *changes);
}

JsonValue* web_indexed_db_json_number(double value)
{
    return new JsonValue(value);
}

JsonValue* web_indexed_db_json_string(FlatPtr value)
{
    return new JsonValue(Utf16String::from_raw(value).to_utf8());
}

JsonValue* web_indexed_db_json_binary(ReadonlyBytes bytes)
{
    return new JsonValue(MUST(String::formatted("{}", bytes)));
}

JsonValue* web_indexed_db_json_null()
{
    return new JsonValue;
}

JsonValue* web_indexed_db_json_array()
{
    return new JsonValue(JsonArray {});
}

void web_indexed_db_json_array_append(JsonValue* array, JsonValue* value)
{
    array->as_array().must_append(move(*value));
    delete value;
}

// Where the browser process keeps the databases of each storage key this thread loaded, by the key's string.
static HashMap<String, StorageAPI::StorageAreaId>& persisted_database_areas()
{
    static thread_local NeverDestroyed<HashMap<String, StorageAPI::StorageAreaId>> areas;
    return *areas;
}

void web_indexed_db_load_persisted_databases(void* environment, FlatPtr key, void* ctx, void (*on_database)(void*, FlatPtr name, FlatPtr value))
{
    // NB: Tests run side by side in processes of their own that share one origin, and the databases of one would show
    //     up in another. So in test mode, each process keeps its databases to itself.
    if (HTML::Window::in_test_mode())
        return;
    auto key_string = Utf16String::from_raw(key).to_utf8();
    auto* client = ServiceWorker::cache_storage_client_for_this_thread();
    if (persisted_database_areas().contains(key_string) || !client)
        return;
    auto stored = client->load_indexed_databases(*static_cast<HTML::EnvironmentSettingsObject*>(environment));
    if (!stored.has_value())
        return;
    persisted_database_areas().set(key_string, stored->area_id);
    for (size_t i = 0; i < stored->names.size() && i < stored->values.size(); ++i)
        on_database(ctx, stored->names[i].raw_identity(), stored->values[i].raw_identity());
}

void web_indexed_db_store_persisted_database(FlatPtr key, FlatPtr name, FlatPtr value)
{
    auto* client = ServiceWorker::cache_storage_client_for_this_thread();
    auto area = persisted_database_areas().get(Utf16String::from_raw(key).to_utf8());
    if (!client || !area.has_value())
        return;
    if (!value) {
        client->remove_cache(*area, Utf16String::from_raw(name));
        return;
    }
    client->store_cache(*area, Utf16String::from_raw(name), Utf16String::from_raw(value));
}

// NB: The timer belongs to the agent of this thread. A worker's agent lets go of it before its heap goes, which a root
//     outliving the heap would reach into.
static thread_local GC::Root<Web::Platform::Timer>* s_storing_timer = nullptr;

namespace Web::IndexedDB {

void store_changed_databases_now()
{
    web_rust_indexed_db_store_changed_databases(JS::HostABI::vm_to_abi(JS::VM::the()));
}

void forget_storing_timer_of_this_agent()
{
    if (!s_storing_timer)
        return;
    if (*s_storing_timer)
        (*s_storing_timer)->stop();
    delete s_storing_timer;
    s_storing_timer = nullptr;
}

}

void web_indexed_db_schedule_storing_databases()
{
    // NB: The databases that changed are stored together, so that a burst of transactions writes each of them once.
    static constexpr auto store_delay = AK::Duration::from_milliseconds(500);
    if (!s_storing_timer)
        s_storing_timer = new GC::Root<Platform::Timer>;
    auto& timer = *s_storing_timer;
    if (timer && timer->is_active())
        return;
    timer = GC::make_root(Platform::Timer::create_single_shot(GC::Heap::the(), store_delay, GC::create_function(GC::Heap::the(), [] {
        web_rust_indexed_db_store_changed_databases(JS::HostABI::vm_to_abi(JS::VM::the()));
    })));
    timer->start();
}
