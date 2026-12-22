/*
 * Copyright (c) 2023, Andrew Kaster <akaster@serenityos.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Debug.h>
#include <LibCompositing/FontServiceClient.h>
#include <LibCore/EventLoop.h>
#include <LibGC/Function.h>
#include <LibImageDecoderClient/Client.h>
#include <LibJS/Runtime/ArrayBuffer.h>
#include <LibMediaClient/Client.h>
#include <LibRequests/RequestClient.h>
#include <LibWeb/WebLocks/RemoteLocks.h>
#include <LibWeb/Bindings/MainThreadVM.h>
#include <LibWeb/Bindings/Wrappable.h>
#include <LibWeb/Bindings/WrapperWorld.h>
#include <LibWeb/Compositor/CompositorConnection.h>
#include <LibWeb/DOMURL/DOMURL.h>
#include <LibWeb/FileAPI/BlobURLStore.h>
#include <LibWeb/HTML/BroadcastChannel.h>
#include <LibWeb/HTML/EventLoop/EventLoop.h>
#include <LibWeb/HTML/EventLoop/Task.h>
#include <LibWeb/HTML/EventNames.h>
#include <LibWeb/HTML/Scripting/Agent.h>
#include <LibWeb/HTML/Scripting/Environments.h>
#include <LibWeb/HTML/Scripting/TemporaryExecutionContext.h>
#include <LibWeb/Bindings/RustInterface.h>
#include <LibWeb/HTML/MessagePort.h>
#include <LibWeb/HTML/StructuredSerialize.h>
#include <LibWeb/HTML/WorkerAgentParent.h>
#include <LibWeb/HTML/WorkerGlobalScope.h>
#include <LibWeb/HighResolutionTime/TimeOrigin.h>
#include <LibWeb/Loader/LoaderConfig.h>
#include <LibWeb/Loader/ResourceLoader.h>
#include <LibWeb/PermissionsAPI/PermissionStore.h>
#include <LibWeb/Platform/FontPlugin.h>
#include <LibWeb/Platform/ImageCodecPlugin.h>
#include <LibWeb/Platform/RemoteImageCodecPlugin.h>
#include <LibWeb/DOM/AbortSignal.h>
#include <LibWeb/Fetch/BodyInit.h>
#include <LibWeb/Fetch/Fetching/Fetching.h>
#include <LibWeb/Fetch/Headers.h>
#include <LibWeb/Fetch/Infrastructure/HTTP/Bodies.h>
#include <LibWeb/Fetch/Request.h>
#include <LibWeb/Fetch/Response.h>
#include <LibJS/Runtime/JSONObject.h>
#include <LibJS/Runtime/NativeFunction.h>
#include <LibWeb/Push/PushEvent.h>
#include <LibWeb/ServiceWorker/ServiceWorkerGlobalScope.h>
#include <LibWeb/ServiceWorker/EventNames.h>
#include <LibWeb/ServiceWorker/Client.h>
#include <LibWeb/ServiceWorker/ExtendableEvent.h>
#include <LibWeb/ServiceWorker/ExtendableMessageEvent.h>
#include <LibWeb/ServiceWorker/FetchEvent.h>
#include <LibWeb/Streams/ReadableStreamDefaultReader.h>
#include <LibWeb/WebRTC/RTCEncodedAudioFrame.h>
#include <LibWeb/WebRTC/RTCRtpScriptTransformer.h>
#include <LibWeb/WebRTC/RTCTransformEvent.h>
#include <WebContent/Worker/ConnectionFromClient.h>
#include <WebContent/Worker/DedicatedWorkerThreadLink.h>
#include <WebContent/Worker/PageHost.h>
#include <WebContent/Worker/WorkerHost.h>
#include <WebContent/Worker/WorkerThread.h>

namespace WebWorker {

void ConnectionFromClient::connect_to_request_server(IPC::TransportHandle handle, int client_id, Optional<Utf16String> top_level_site)
{
    // NB: Without a client a fetch fails as a network error, and without a loader it would take the whole process down.
    if (!Web::ResourceLoader::is_initialized())
        Web::ResourceLoader::initialize(JS::VM::the().heap());

    auto connect = [&] -> ErrorOr<void> {
        auto transport = TRY(handle.create_transport());
        // Querying the client ID runs the event loop and could dispatch a request before the client is ready.
        auto request_client = TRY(try_make_ref_counted<Requests::RequestClient>(move(transport), client_id));
        Web::ResourceLoader::the().set_client(top_level_site, move(request_client));
        return {};
    };
    if (auto result = connect(); result.is_error())
        dbgln("Failed to connect to resource loader: {}", result.error());

    // A real connection loss defers this callback. Exercise the case where the replacement connection arrives before
    // that deferred callback runs.
    if (auto request_server_died_callback = move(m_request_server_died_callback_for_testing))
        request_server_died_callback();
}

void ConnectionFromClient::simulate_request_server_connection_loss_and_reconnect_for_testing(IPC::TransportHandle replacement_handle, int client_id, Optional<Utf16String> top_level_site)
{
    if (auto disconnected_client = Web::ResourceLoader::the().take_client_for_testing(top_level_site))
        m_request_server_died_callback_for_testing = move(disconnected_client->on_request_server_died);

    connect_to_request_server(move(replacement_handle), client_id, move(top_level_site));
}

ErrorOr<NonnullOwnPtr<IPC::Transport>> ConnectionFromClient::request_media_server_transport()
{
    auto response = send_sync_but_allow_failure<Messages::WebWorkerClient::RequestMediaServerConnection>();
    if (!response || !response->handle().has_value())
        return Error::from_string_literal("The Browser did not connect a media server");
    return response->take_handle()->create_transport();
}

ErrorOr<NonnullOwnPtr<IPC::Transport>> ConnectionFromClient::request_image_decoder_transport()
{
    auto response = send_sync_but_allow_failure<Messages::WebWorkerClient::RequestImageDecoderConnection>();
    if (!response || !response->handle().has_value())
        return Error::from_string_literal("The Browser did not connect an image decoder");
    return response->take_handle()->create_transport();
}

void ConnectionFromClient::connect_to_compositor()
{
    // NB: This process may host a page too, so a worker without a compositor goes on without one.
    auto response = send_sync_but_allow_failure<Messages::WebWorkerClient::RequestCompositorConnection>();
    // NB: Generation 0 means that the Browser has not launched its first Compositor yet, which it does once its
    //     system probe reports on a first run.
    m_compositor_is_launching = response && !response->handle().has_value() && response->compositor_generation() == 0;
    if (!response || !response->handle().has_value())
        return;
    m_compositor_generation = response->compositor_generation();
    auto transport_or_error = response->take_handle()->create_transport();
    if (transport_or_error.is_error()) {
        dbgln("Failed to connect to the compositor: {}", transport_or_error.error());
        return;
    }
    m_compositor_connection = adopt_ref(*new Web::Compositor::CompositorConnection(transport_or_error.release_value()));
    m_compositor_connection->on_compositor_lost = [this] {
        m_page_host->compositor_process_lost();
    };
}

void ConnectionFromClient::compositor_process_reconnected(u64 compositor_generation)
{
    if (!m_did_ask_for_compositor_connection || m_compositor_generation == compositor_generation)
        return;
    // NB: The connection to the Compositor that went away may not have noticed yet, and must not later tell the page
    //     of a loss that this already did.
    if (m_compositor_connection)
        m_compositor_connection->on_compositor_lost = nullptr;
    m_page_host->compositor_process_lost();
    m_compositor_connection = nullptr;
    m_did_ask_for_compositor_connection = false;
    m_page_host->compositor_process_reconnected();
}

Web::Compositor::CompositorConnection* ConnectionFromClient::compositor_process_connection()
{
    // NB: Few workers ever draw, so a worker connects when it first has something for the compositor. It asks once for
    //     each Compositor process.
    if (!exchange(m_did_ask_for_compositor_connection, true)) {
        connect_to_compositor();
        if (!m_compositor_connection && m_compositor_is_launching && wait_for_compositor_launch())
            connect_to_compositor();
    }
    if (!m_compositor_connection || !m_compositor_connection->is_open())
        return nullptr;
    return m_compositor_connection.ptr();
}

void ConnectionFromClient::set_site_compatibility_data(JsonValue data)
{
    auto parsed_data = Web::SiteCompatibilityData::from_json(data);
    if (parsed_data.is_error()) {
        warnln("Ignoring invalid site compatibility data: {}", parsed_data.error());
        return;
    }
    Web::set_site_compatibility_data(parsed_data.release_value());
}

void ConnectionFromClient::set_permission_snapshot(Web::Permissions::PermissionSnapshot snapshot)
{
    Web::PermissionsAPI::PermissionStore::the().apply_snapshot(move(snapshot));
}

void ConnectionFromClient::set_user_agent(String user_agent)
{
    Web::update_loader_config([&](auto& config) { config.user_agent = move(user_agent); });
}

void ConnectionFromClient::set_navigator_compatibility_mode(Web::NavigatorCompatibilityMode mode)
{
    Web::ResourceLoader::set_navigator_compatibility_mode(mode);
}

void ConnectionFromClient::set_preferred_languages(Vector<String> preferred_languages)
{
    Web::update_loader_config([&](auto& config) { config.preferred_languages = move(preferred_languages); });
}

void ConnectionFromClient::close_worker()
{
    m_was_told_to_close = true;
    begin_closing();
}

void ConnectionFromClient::begin_closing()
{
    if (m_worker_host) {
        m_worker_host->terminate();
        return;
    }
    JS::VM::the().request_interrupt();
    Web::HTML::current_event_loop().destroy_once_script_has_finished();
}

void ConnectionFromClient::die()
{
    if (m_shutdown_finished)
        return;

    m_lost_browser_connection = true;
    begin_closing();
}

void ConnectionFromClient::did_lose_peer_during_sync_request()
{
    // NB: Whatever made the request cannot be unwound from here, and a thread cannot take its process with it. So, the
    //     script stops, and the request fails. That is every caller's to handle, as the connection is shut down from the
    //     event loop the script returns to.
    m_lost_browser_connection = true;
    m_script_abort_handle->abort_script();
    deferred_invoke([this] {
        shutdown();
    });
}

void ConnectionFromClient::set_up_agent_services()
{
    m_page_host->ensure_compositor_host();

    MediaClient::Client::set_transport_factory([this] {
        return request_media_server_transport();
    });

    // Many workers never decode an image, so the Browser connects this one to a decoder when it first has one to decode.
    Web::Platform::ImageCodecPlugin::install(*new Web::Platform::RemoteImageCodecPlugin(
        [this] -> ErrorOr<NonnullRefPtr<ImageDecoderClient::Client>> {
            return try_make_ref_counted<ImageDecoderClient::Client>(TRY(request_image_decoder_transport()));
        },
        [this] { async_did_release_image_decoder(); }));
}

void ConnectionFromClient::shut_down_agent()
{
    release_agent_state();
    MediaClient::Client::set_transport_factory(nullptr);
    Web::Bindings::shut_down_agent();
    finish_shutdown();
}

void ConnectionFromClient::release_agent_state()
{
    if (is_open())
        async_did_close_worker();

    if (m_dedicated_worker_thread_link) {
        if (m_lost_browser_connection && !m_was_told_to_close)
            m_dedicated_worker_thread_link->report_death_to_owner();
        else
            m_dedicated_worker_thread_link->report_close_to_owner();
    }

    if (m_worker_host)
        m_worker_host->run_closing_steps();
    m_worker_host = nullptr;

    m_transformers.clear();
    m_pending_transform_inits.clear();
    m_requested_files.clear();
    m_request_server_died_callback_for_testing = nullptr;
    if (m_compositor_connection)
        m_compositor_connection->on_compositor_lost = nullptr;
    m_page_host = nullptr;
}

void ConnectionFromClient::finish_shutdown()
{
    m_shutdown_finished = true;
    m_compositor_connection = nullptr;

    // NB: What the worker reported last still has to reach the client.
    transport().flush();
}

void ConnectionFromClient::request_file(Web::FileRequest request)
{
    auto request_id = ++last_id;

    auto path = request.path();
    m_requested_files.set(request_id, move(request));
    async_did_request_file(path, request_id);
}

void ConnectionFromClient::blob_url_entry_removed(Utf16String url)
{
    if (auto url_record = Web::DOMURL::parse(url.utf16_view()); url_record.has_value())
        Web::FileAPI::remove_entry_from_blob_url_store(*url_record);
}

ConnectionFromClient::ConnectionFromClient(NonnullOwnPtr<IPC::Transport> transport, RefPtr<DedicatedWorkerThreadLink> dedicated_worker_thread_link)
    : IPC::ConnectionFromClient<WebWorkerClientEndpoint, WebWorkerServerEndpoint>(*this, move(transport), 1)
    , m_page_host(PageHost::create(*this))
    , m_dedicated_worker_thread_link(move(dedicated_worker_thread_link))
    , m_script_abort_handle(Web::HTML::surrounding_agent().script_abort_handle())
{
    // The UI process started this worker agent, and die() ends it. So, once the UI process has closed the connection —
    // e.g. because the page terminated the worker while it was still starting — shut down right away, rather than handle
    // startup messages and make sync requests on a closed connection.
    set_peer_owns_this_process(true);
    Web::ServiceWorker::set_cache_storage_client_for_this_thread(this);

    Web::HTML::current_event_loop().set_on_destroyed([] {
        Core::EventLoop::current().quit(0);
    });

    // NB: The thread that handles close_worker() may be stuck in script, so that message and the loss of the client have
    //     to abort the script from the IO thread, for this thread to get to them at all.
    this->transport().set_incoming_message_observer([script_abort_handle = m_script_abort_handle](ReadonlyBytes message) {
        struct [[gnu::packed]] Header {
            u32 endpoint_magic;
            i32 message_id;
        };
        if (!message.is_empty()) {
            if (message.size() < sizeof(Header))
                return;
            auto const& header = *reinterpret_cast<Header const*>(message.data());
            if (header.endpoint_magic != WebWorkerServerEndpoint::static_magic() || header.message_id != Messages::WebWorkerServer::CloseWorker::static_message_id())
                return;
        }
        script_abort_handle->abort_script();
    });
}

ConnectionFromClient::~ConnectionFromClient()
{
    if (Web::ServiceWorker::cache_storage_client_for_this_thread() == this)
        Web::ServiceWorker::set_cache_storage_client_for_this_thread(nullptr);
}

// NB: Each worker runs on a thread of its own, which talks to the browser process over this connection alone.
Optional<Web::ServiceWorker::StoredCaches> ConnectionFromClient::load_caches(Web::HTML::EnvironmentSettingsObject&)
{
    auto response = send_sync_but_allow_failure<Messages::WebWorkerClient::ConnectToCacheStorage>();
    if (!response || !response->area_id().has_value())
        return {};
    return Web::ServiceWorker::StoredCaches { *response->area_id(), response->take_names(), {} };
}

Vector<Optional<Utf16String>> ConnectionFromClient::read_caches(Web::StorageAPI::StorageAreaId area_id, Vector<Utf16String> names)
{
    async_read_caches(area_id, move(names));
    auto answer = wait_for_specific_endpoint_message<Messages::WebWorkerServer::DidReadCaches>(MayCancel::Yes);
    if (!answer || answer->area_id() != area_id)
        return {};
    return answer->take_values();
}

void ConnectionFromClient::did_read_caches(Web::StorageAPI::StorageAreaId, Vector<Optional<Utf16String>>)
{
    // NB: read_caches() takes its answer as it waits, so only one it gave up on arrives here.
}

void ConnectionFromClient::store_cache(Web::StorageAPI::StorageAreaId area_id, Utf16String const& name, Utf16String const& value)
{
    async_store_cache(area_id, name, value);
}

Optional<ByteBuffer> ConnectionFromClient::file_system_request(Web::HTML::EnvironmentSettingsObject&, ByteBuffer const& request)
{
    auto response = send_sync_but_allow_failure<Messages::WebWorkerClient::FileSystemRequest>(request);
    if (!response)
        return {};
    return response->take_response();
}

void ConnectionFromClient::remove_cache(Web::StorageAPI::StorageAreaId area_id, Utf16String const& name)
{
    async_remove_cache(area_id, name);
}

Web::Page& ConnectionFromClient::page()
{
    return m_page_host->page();
}

Web::Page const& ConnectionFromClient::page() const
{
    return m_page_host->page();
}

void ConnectionFromClient::start_worker(URL::URL url, Web::HTML::WorkerType type, Web::HTML::RequestCredentials credentials, String name, Web::HTML::TransferDataEncoder implicit_port, Web::HTML::SerializedEnvironmentSettingsObject outside_settings, Web::HTML::AgentType agent_type, URL::Origin origin, Web::HTML::EnvironmentId environment_id, bool has_process_to_itself)
{
    // Shutting down the agent drains the event queue after the agent state is released, and that can deliver a start
    // the client sent before the worker was closed. Then there's no page to run the worker in, and nobody waits for it.
    if (!m_page_host)
        return;

    m_worker_host = make_ref_counted<WorkerHost>(move(url), type, move(name));

    bool const is_shared = agent_type == Web::HTML::AgentType::SharedWorker;
    VERIFY(is_shared || agent_type == Web::HTML::AgentType::DedicatedWorker || agent_type == Web::HTML::AgentType::ServiceWorker);
    m_worker_host->set_is_service_worker(agent_type == Web::HTML::AgentType::ServiceWorker);
    if (m_worker_host->is_service_worker() && m_dedicated_worker_thread_link) {
        m_worker_host->set_service_worker_script_resource(Web::ServiceWorker::take_service_worker_script_resource(m_dedicated_worker_thread_link->owner_token()));
        m_worker_host->set_service_worker_imported_scripts(Web::ServiceWorker::take_service_worker_imported_scripts(m_dedicated_worker_thread_link->owner_token()));
    }

    // FIXME: Add an assertion that the agent_type passed here is the same that was passed to initialize_agent()

    m_worker_host->set_on_script_ready(GC::create_function(GC::Heap::the(), GC::captures(make_weak_ptr<ConnectionFromClient>()), [](auto& connection) {
        if (!connection)
            return;
        auto pending = move(connection->m_pending_transform_inits);
        for (auto& entry : pending)
            connection->run_transform_init(entry.key, move(entry.value));
        auto pending_events = move(connection->m_pending_service_worker_events);
        for (auto& event : pending_events)
            connection->dispatch_service_worker_event(move(event.type), move(event.on_done), move(event.event_data));
        auto pending_fetches = move(connection->m_pending_service_worker_fetches);
        for (auto& fetch : pending_fetches)
            connection->dispatch_service_worker_fetch(move(fetch.request), move(fetch.on_done));
    }));

    // A service worker shows its notifications through the client that runs it. Its script may use these from its first
    // line on, as it is evaluated.
    if (m_worker_host->is_service_worker() && m_dedicated_worker_thread_link) {
        m_worker_host->on_global_scope_created = [link = m_dedicated_worker_thread_link](Web::HTML::WorkerGlobalScope& global_scope) {
            auto& service_worker_global = static_cast<Web::ServiceWorker::ServiceWorkerGlobalScope&>(global_scope);
            service_worker_global.set_show_notification_handler([link](Web::ServiceWorker::ServiceWorkerNotificationRequest request) {
                link->report_notification_to_owner(move(request));
            });
            service_worker_global.set_open_window_handler([link](URL::URL url) {
                link->report_open_window_to_owner(move(url));
            });
            service_worker_global.set_navigation_preload_handler([link](u64 request_id, Web::ServiceWorker::ServiceWorkerNavigationPreloadCommand command) {
                link->report_navigation_preload_command_to_owner(request_id, move(command));
            });
            service_worker_global.set_clients_handler([link](u64 request_id, Web::ServiceWorker::ServiceWorkerClientsCommand command) {
                link->report_clients_command_to_owner(request_id, move(command));
            });
        };
    }

    m_worker_host->run(page(), move(implicit_port), outside_settings, credentials, is_shared, move(origin), move(environment_id), has_process_to_itself);
}

// https://w3c.github.io/ServiceWorker/#dom-serviceworker-postmessage-message-options (step 6.2): the task that delivers
// a message a client posted at the worker's global.
static GC::Ref<Web::ServiceWorker::ExtendableEvent> create_service_worker_message_event(JS::Realm& realm, Web::ServiceWorker::ServiceWorkerGlobalScope& destination, Web::ServiceWorker::ServiceWorkerMessage message)
{
    auto time_stamp = Web::HighResolutionTime::current_high_resolution_time(realm.global_object());

    // 1. Let source be determined by switching on the type of incumbentGlobal.
    Web::ServiceWorker::ExtendableMessageEvent::Source source;
    if (message.source.has_value())
        source = Web::ServiceWorker::Client::create(destination, move(*message.source));

    // 2. Let origin be the serialization of incumbentSettings's origin.
    auto origin = Utf16String::from_utf8(message.origin);

    // 3. Let destination be the ServiceWorkerGlobalScope object associated with serviceWorker.
    // 4. Let deserializeRecord be StructuredDeserializeWithTransfer(serializeWithTransferResult, destination's Realm).
    //    If this throws an exception, catch it, fire a functional event named messageerror at destination, using
    //    ExtendableMessageEvent, with the origin attribute initialized to origin and the source attribute initialized to
    //    source, and then abort these steps.
    auto message_error = [&] {
        return Web::ServiceWorker::ExtendableMessageEvent::create(Web::HTML::EventNames::messageerror, JS::js_null(), move(origin), move(source), {}, time_stamp);
    };
    // NB: A SharedArrayBuffer cannot be deserialized in the worker's agent cluster.
    if (message.holds_shared_memory)
        return message_error();
    auto deserialize_record = Web::HTML::structured_deserialize_with_transfer(message.serialize_with_transfer_result, realm);
    if (deserialize_record.is_exception())
        return message_error();

    // 5. Let messageClone be deserializeRecord.[[Deserialized]].
    auto message_clone = deserialize_record.value().deserialized;

    // 6. Let newPorts be a new frozen array consisting of all MessagePort objects in deserializeRecord.[[TransferredValues]],
    //    if any, maintaining their relative order.
    Vector<GC::Ref<Web::HTML::MessagePort>> new_ports;
    for (auto const& transferred : deserialize_record.value().transferred_values) {
        if (auto* port = Web::Bindings::impl_from<Web::HTML::MessagePort>(transferred.ptr()))
            new_ports.append(*port);
    }

    // 7. Let e be the result of creating an event named message, using ExtendableMessageEvent, with the origin attribute
    //    initialized to origin, the source attribute initialized to source, the data attribute initialized to
    //    messageClone, and the ports attribute initialized to newPorts.
    return Web::ServiceWorker::ExtendableMessageEvent::create(Web::HTML::EventNames::message, message_clone, move(origin), move(source), move(new_ports), time_stamp);
}

void ConnectionFromClient::dispatch_service_worker_event(Utf16FlyString type, Function<void(bool succeeded)> on_done, Optional<Web::ServiceWorker::ServiceWorkerEventData> event_data)
{
    // NB: The event can come before the worker is told to start, and is fired once its script has run.
    if (m_worker_host && !m_worker_host->is_service_worker()) {
        on_done(false);
        return;
    }
    if (!m_worker_host || !m_worker_host->script_has_run()) {
        m_pending_service_worker_events.append({ move(type), move(on_done), move(event_data) });
        return;
    }
    auto global_scope = m_worker_host->global_scope();
    if (!global_scope || global_scope->is_closing()) {
        on_done(false);
        return;
    }

    // https://w3c.github.io/ServiceWorker/#install (step 11) and https://w3c.github.io/ServiceWorker/#activate (step 10)
    auto& realm = Web::HTML::relevant_realm(*global_scope);
    Web::HTML::TemporaryExecutionContext context(realm, Web::HTML::TemporaryExecutionContext::CallbacksEnabled::Yes);
    // https://w3c.github.io/push-api/#receiving-a-push-message (step 6): fire a push event with the message's data.
    auto time_stamp = Web::HighResolutionTime::current_high_resolution_time(realm.global_object());
    auto& service_worker_global = static_cast<Web::ServiceWorker::ServiceWorkerGlobalScope&>(*global_scope);
    bool is_notification_click = event_data.has_value() && event_data->clicked_notification.has_value();
    bool is_message = event_data.has_value() && event_data->message.has_value();
    GC::Ref<Web::ServiceWorker::ExtendableEvent> event = is_notification_click
        ? Web::ServiceWorker::ExtendableEvent::create("notificationclick"_utf16_fly_string, {}, time_stamp)
        : is_message
        ? create_service_worker_message_event(realm, service_worker_global, move(*event_data->message))
        : event_data.has_value()
        ? GC::Ref<Web::ServiceWorker::ExtendableEvent> { Web::Push::PushEvent::create_for_message(move(event_data->push_data), time_stamp) }
        : Web::ServiceWorker::ExtendableEvent::create(type, {}, time_stamp);
    event->set_is_trusted(true);
    if (is_notification_click) {
        // https://notifications.spec.whatwg.org/#activating-a-notification: the event names the notification clicked.
        // NB: Notifications live in the client's window, so the worker gets one as a plain object with what it showed.
        auto const& clicked = *event_data->clicked_notification;
        auto& vm = realm.vm();
        auto wrapper = Web::Bindings::wrap(Web::Bindings::host_defined_wrapper_world(realm), realm, event);
        Web::Bindings::preserve_wrapper(*event, *wrapper);
        auto notification = JS::Object::create(realm, realm.intrinsics().object_prototype());
        auto set = [&](JS::Object& object, StringView name, JS::Value value) {
            MUST(object.create_data_property_or_throw(JS::PropertyKey { Utf16FlyString::from_utf8_without_validation(name.bytes()) }, value));
        };
        set(notification, "title"sv, JS::PrimitiveString::create(vm, clicked.title));
        set(notification, "body"sv, JS::PrimitiveString::create(vm, clicked.body));
        set(notification, "tag"sv, JS::PrimitiveString::create(vm, clicked.tag));
        set(notification, "icon"sv, JS::PrimitiveString::create(vm, clicked.icon.has_value() ? Utf16String::from_utf8(clicked.icon->serialize()) : Utf16String {}));
        auto data = JS::js_null();
        if (clicked.data_json.has_value()) {
            if (auto parsed = JS::JSONObject::parse_json(vm, clicked.data_json->utf16_view()); !parsed.is_error())
                data = parsed.release_value();
        }
        set(notification, "data"sv, data);
        // NB: A click closes the notification already, so close() has nothing left to do.
        set(notification, "close"sv, JS::NativeFunction::create(realm, [](JS::VM&) -> JS::ThrowCompletionOr<JS::Value> { return JS::js_undefined(); }, 0, "close"_utf16_fly_string, &realm));
        set(*wrapper, "notification"sv, notification);
        set(*wrapper, "action"sv, JS::PrimitiveString::create(vm, Utf16String {}));
        service_worker_global.set_handling_notification_click(true);
    }
    global_scope->dispatch_event(event);
    // NB: The callback goes back to the owner's thread and holds nothing of this heap.
    struct DoneCallback {
        GC_HOLDS_NO_CELL_EDGES;
        Function<void(bool)> function;
    };
    event->when_lifetime_promises_settle(realm, GC::create_function(realm.heap(), GC::captures(GC::Ref { service_worker_global }, DoneCallback { move(on_done) }, is_notification_click), [](auto& global, auto& on_done, auto& was_notification_click, bool rejected) {
        // NB: Windows may open only while the click is handled.
        if (was_notification_click)
            global->set_handling_notification_click(false);
        on_done.function(!rejected);
    }));
}

// A response of a service worker whose body is still being read.
struct PendingServiceWorkerResponse : RefCounted<PendingServiceWorkerResponse> {
    GC_HOLDS_NO_CELL_EDGES;
    Web::ServiceWorker::ServiceWorkerFetchResponse response;
    Function<void(Web::ServiceWorker::ServiceWorkerFetchOutcome)> on_done;
};

static Web::ServiceWorker::ServiceWorkerFetchResponse service_worker_network_error()
{
    Web::ServiceWorker::ServiceWorkerFetchResponse response;
    response.is_network_error = true;
    return response;
}

// The body of a worker's response that the client reads while the worker still reads it. A body the worker never
// finishes, as when the worker goes away, fails for the client.
struct StreamingServiceWorkerBody : RefCounted<StreamingServiceWorkerBody> {
    // NB: The reader is held by a root, not as an edge of a cell.
    GC_HOLDS_NO_CELL_EDGES;
    RefPtr<Web::ServiceWorker::ServiceWorkerBodyPipe> pipe;
    GC::Root<Web::Streams::ReadableStreamDefaultReader> reader;
    GC::Root<JS::Realm> realm;

    ~StreamingServiceWorkerBody()
    {
        if (pipe)
            pipe->fail("The service worker went away before its response body ended"sv);
    }

    void cancel_reading()
    {
        auto reader_to_cancel = move(reader);
        if (!reader_to_cancel)
            return;
        Web::HTML::TemporaryExecutionContext context(*realm, Web::HTML::TemporaryExecutionContext::CallbacksEnabled::Yes);
        (void)reader_to_cancel->cancel(JS::js_undefined());
    }
};

// The answer to a fetch event that waits for the worker's own fetch of the same page.
struct WaitingForOwnFetch : RefCounted<WaitingForOwnFetch> {
    GC_HOLDS_NO_CELL_EDGES;
    Function<void(Web::ServiceWorker::ServiceWorkerFetchOutcome)> on_done;
};

// The response a worker answered a fetch event with, which goes to the client's thread.
static void send_service_worker_response(JS::Realm& realm, Function<void(Web::ServiceWorker::ServiceWorkerFetchOutcome)> on_done, GC::Ref<Web::Fetch::Response> response, bool may_be_from_cache_storage)
{
    auto view = response->response();
    // NB: A filtered response goes over as its internal response and its type, and the client filters it again.
    //     An opaque response hides its status, headers and body from the worker, but the client needs them: a
    //     cross-origin classic script or image answered by the worker reads the response's unsafe response, as
    //     it does without a worker.
    auto internal = view->unsafe_response();
    Web::ServiceWorker::ServiceWorkerFetchResponse result;
    result.is_network_error = view->type() == Web::Fetch::Infrastructure::Response::Type::Error;
    result.type = view->type();
    result.status = internal->status();
    result.status_message = internal->status_message();
    result.headers = internal->header_list()->headers();
    result.url_list = internal->url_list();
    result.from_cache_storage = may_be_from_cache_storage && view->record()->is_from_cache_storage();
    auto body = internal->body();
    if (!body || result.is_network_error) {
        on_done(move(result));
        return;
    }

    // NB: A body whose bytes are all known goes to the other thread in one piece.
    if (body->source().has_value()) {
        auto pending = adopt_ref(*new PendingServiceWorkerResponse);
        pending->response = move(result);
        pending->on_done = move(on_done);
        auto process_body = GC::create_function(realm.heap(), GC::captures(pending), [](auto& pending, ByteBuffer bytes) {
            pending->response.body = move(bytes);
            if (auto on_done = move(pending->on_done))
                on_done(move(pending->response));
        });
        auto process_body_error = GC::create_function(realm.heap(), GC::captures(pending), [](auto& pending, JS::Value) {
            if (auto on_done = move(pending->on_done))
                on_done(service_worker_network_error());
        });
        body->fully_read(realm, process_body, process_body_error, GC::Ref { realm.global_object() });
        return;
    }

    // Any other body, such as that of a fetch() the worker made, streams to the client as the worker reads it: the client
    // gets the status and headers at once, so that server-sent events, long polling and large downloads work through
    // the worker as without it.
    auto streaming = adopt_ref(*new StreamingServiceWorkerBody);
    streaming->pipe = Web::ServiceWorker::ServiceWorkerBodyPipe::create();
    streaming->realm = realm;
    result.body_pipe = streaming->pipe;
    result.body_channel = streaming->pipe->channel();
    auto process_chunk = GC::create_function(realm.heap(), GC::captures(streaming), [](auto& streaming, ByteBuffer bytes) {
        if (streaming->pipe->is_cancelled()) {
            streaming->cancel_reading();
            return;
        }
        streaming->pipe->push(move(bytes));
    });
    auto process_end = GC::create_function(realm.heap(), GC::captures(streaming), [](auto& streaming) {
        streaming->pipe->finish();
        streaming->reader = nullptr;
    });
    auto process_error = GC::create_function(realm.heap(), GC::captures(streaming), [](auto& streaming, JS::Value) {
        streaming->pipe->fail("The service worker's response body failed"sv);
        streaming->reader = nullptr;
    });
    {
        // NB: Reading the stream may run its pull steps, which need a running execution context.
        Web::HTML::TemporaryExecutionContext context(realm, Web::HTML::TemporaryExecutionContext::CallbacksEnabled::Yes);
        streaming->reader = body->incrementally_read(realm, process_chunk, process_end, process_error, GC::Ref { realm.global_object() });
    }
    on_done(move(result));
}

// https://w3c.github.io/ServiceWorker/#fire-fetch-event
void ConnectionFromClient::dispatch_service_worker_fetch(Web::ServiceWorker::ServiceWorkerFetchRequest request, Function<void(Web::ServiceWorker::ServiceWorkerFetchOutcome)> on_done)
{
    if (m_worker_host && !m_worker_host->is_service_worker()) {
        m_early_navigation_preload_responses.remove(request.navigation_preload_id);
        on_done({});
        return;
    }
    if (!m_worker_host || !m_worker_host->script_has_run()) {
        m_pending_service_worker_fetches.append({ move(request), move(on_done) });
        return;
    }
    auto global_scope = m_worker_host->global_scope();
    if (!global_scope || global_scope->is_closing()) {
        m_early_navigation_preload_responses.remove(request.navigation_preload_id);
        on_done({});
        return;
    }

    auto& realm = Web::HTML::relevant_realm(*global_scope);
    Web::HTML::TemporaryExecutionContext context(realm, Web::HTML::TemporaryExecutionContext::CallbacksEnabled::Yes);

    // 1. Let request be a new Request object whose request is a copy of the request of the client, in the worker's realm.
    auto infrastructure_request = Web::Fetch::Infrastructure::Request::create();
    infrastructure_request->set_method(move(request.method));
    infrastructure_request->set_url(move(request.url));
    infrastructure_request->set_header_list(HTTP::HeaderList::create(move(request.headers)));
    infrastructure_request->set_mode(request.mode);
    infrastructure_request->set_credentials_mode(request.credentials_mode);
    infrastructure_request->set_redirect_mode(request.redirect_mode);
    infrastructure_request->set_destination(request.destination);
    infrastructure_request->set_cache_mode(request.cache_mode);

    // 2. Let e be the result of creating an event with FetchEvent, and fire it at the worker's global object.
    auto navigation_preload_id = request.navigation_preload_id;
    auto event = Web::ServiceWorker::FetchEvent::create_for_request(realm, infrastructure_request, move(request.client_id), move(request.resulting_client_id), navigation_preload_id != 0);
    // NB: The request's body is a body of this realm over the bytes the client sent, so that the worker can read it,
    //     clone it and fetch with it.
    if (request.body.has_value()) {
        auto [body, type] = Web::Fetch::safely_extract_body(realm, request.body.release_value());
        event->request()->set_body(body);
    }
    if (navigation_preload_id != 0) {
        if (auto response = m_early_navigation_preload_responses.take(navigation_preload_id); response.has_value())
            event->settle_preload_response(response.release_value());
        else
            m_fetch_events_awaiting_navigation_preload.set(navigation_preload_id, GC::Weak { *event });
    }
    auto dispatched_at = MonotonicTime::now();
    global_scope->dispatch_event(event);

    // 3. If e's respond-with entered flag is unset, the request goes to the network.
    if (!event->respond_with_entered()) {
        on_done({});
        return;
    }

    // NB: The callback goes back to the owner's thread and holds nothing of this heap.
    struct FetchCallback {
        GC_HOLDS_NO_CELL_EDGES;
        Function<void(Web::ServiceWorker::ServiceWorkerFetchOutcome)> function;
    };
    struct DispatchTime {
        GC_HOLDS_NO_CELL_EDGES;
        MonotonicTime time;
    };
    event->when_response_settles(GC::create_function(realm.heap(), GC::captures(GC::Ref { realm }, GC::Ref { *global_scope }, infrastructure_request, FetchCallback { move(on_done) }, DispatchTime { dispatched_at }), [](auto& realm, auto& global_scope, auto& request, auto& on_done, auto& dispatched_at, GC::Ptr<Web::Fetch::Response> response) {
        if (!response) {
            on_done.function(service_worker_network_error());
            return;
        }

        // AD-HOC: An answer from the worker's cache that the server asked never to reuse makes the browser fetch the
        //         page from the network. A worker that refreshed its cache from the network for this event fetched the
        //         page already; that response serves instead, so that the server sees one request. Should the worker's
        //         fetch fail, as offline, its cached answer serves.
        auto& service_worker_global = static_cast<Web::ServiceWorker::ServiceWorkerGlobalScope&>(*global_scope);
        auto view = response->response();
        GC::Ptr<Web::WebIDL::Promise> own_fetch;
        if (view->record()->is_from_cache_storage() && Web::Fetch::Fetching::service_worker_answer_needs_network(*request, *view->record()))
            own_fetch = service_worker_global.network_fetch_started_since(request->current_url(), dispatched_at.time);
        if (!own_fetch) {
            send_service_worker_response(*realm, move(on_done.function), *response, true);
            return;
        }

        auto waiting = adopt_ref(*new WaitingForOwnFetch);
        waiting->on_done = move(on_done.function);
        auto cached = GC::Ref { *response };
        auto on_fulfilled = GC::create_function(realm->heap(), GC::captures(realm, cached, waiting), [](auto& realm, auto& cached, auto& waiting, JS::Value value) -> Web::WebIDL::ExceptionOr<JS::Value> {
            auto on_done = move(waiting->on_done);
            if (!on_done)
                return JS::js_undefined();
            auto* fetched = value.is_object() ? Web::Bindings::impl_from<Web::Fetch::Response>(&value.as_object()) : nullptr;
            if (fetched) {
                // NB: The worker keeps its response; a clone of it is what the page gets.
                if (auto clone = fetched->clone(*realm); !clone.is_error() && !clone.value()->response()->is_network_error()) {
                    send_service_worker_response(*realm, move(on_done), clone.release_value(), false);
                    return JS::js_undefined();
                }
            }
            // NB: Without a usable response of the worker's own, the cached answer goes, and the browser asks the network.
            send_service_worker_response(*realm, move(on_done), *cached, true);
            return JS::js_undefined();
        });
        auto on_rejected = GC::create_function(realm->heap(), GC::captures(realm, cached, waiting), [](auto& realm, auto& cached, auto& waiting, JS::Value) -> Web::WebIDL::ExceptionOr<JS::Value> {
            // NB: The network cannot be reached, so the worker's cached answer serves as it is.
            if (auto on_done = move(waiting->on_done))
                send_service_worker_response(*realm, move(on_done), *cached, false);
            return JS::js_undefined();
        });
        Web::WebIDL::react_to_promise(*own_fetch, on_fulfilled, on_rejected);
    }));
}

// https://w3c.github.io/ServiceWorker/#handle-fetch (step 23.4.2): the response of the navigation preload settles the
// preloadResponse of the fetch event.
void ConnectionFromClient::deliver_navigation_preload_response(u64 navigation_preload_id, Web::ServiceWorker::ServiceWorkerFetchResponse response)
{
    if (navigation_preload_id == 0)
        return;
    if (auto event = m_fetch_events_awaiting_navigation_preload.take(navigation_preload_id); event.has_value()) {
        if (auto fetch_event = event->ptr())
            fetch_event->settle_preload_response(move(response));
        return;
    }
    // NB: The response can come before its fetch event, while the worker's script still runs. Only a few are kept, so
    //     that responses whose event never comes, as the worker closed, take no memory for long.
    static constexpr size_t max_early_responses = 4;
    if (m_early_navigation_preload_responses.size() >= max_early_responses) {
        auto oldest = NumericLimits<u64>::max();
        for (auto const& entry : m_early_navigation_preload_responses)
            oldest = min(oldest, entry.key);
        m_early_navigation_preload_responses.remove(oldest);
    }
    m_early_navigation_preload_responses.set(navigation_preload_id, move(response));
}

void ConnectionFromClient::answer_navigation_preload(u64 request_id, Web::ServiceWorker::ServiceWorkerNavigationPreloadAnswer answer)
{
    if (!m_worker_host || !m_worker_host->is_service_worker())
        return;
    auto global_scope = m_worker_host->global_scope();
    if (!global_scope)
        return;
    static_cast<Web::ServiceWorker::ServiceWorkerGlobalScope&>(*global_scope).did_answer_navigation_preload(request_id, move(answer));
}

void ConnectionFromClient::answer_clients_command(u64 request_id, Web::ServiceWorker::ServiceWorkerClientsAnswer answer)
{
    if (!m_worker_host || !m_worker_host->is_service_worker())
        return;
    auto global_scope = m_worker_host->global_scope();
    if (!global_scope)
        return;
    static_cast<Web::ServiceWorker::ServiceWorkerGlobalScope&>(*global_scope).did_answer_clients_command(request_id, move(answer));
}

void ConnectionFromClient::replace_service_worker_port(Web::HTML::TransferDataEncoder port, Utf16String client_id, String client_url)
{
    if (!m_worker_host || !m_worker_host->is_service_worker())
        return;
    m_worker_host->replace_service_worker_port(move(port), move(client_id), move(client_url));
}

void ConnectionFromClient::connect_shared_worker(Web::HTML::TransferDataEncoder message_port, Web::HTML::SerializedEnvironmentSettingsObject outside_settings)
{
    if (!m_worker_host)
        return;
    m_worker_host->connect_shared_worker(move(message_port), move(outside_settings));
}

void ConnectionFromClient::handle_file_return(i32 error, Optional<IPC::File> file, i32 request_id)
{
    auto file_request = m_requested_files.take(request_id);

    VERIFY(file_request.has_value());
    VERIFY(file_request.value().on_file_request_finish);

    file_request.value().on_file_request_finish(error != 0 ? Error::from_errno(error) : ErrorOr<i32> { file->take_fd() });
}

void ConnectionFromClient::broadcast_channel_message(Web::HTML::BroadcastChannelMessage message)
{
    Web::HTML::deliver_broadcast_channel_message_locally(move(message));
}

void ConnectionFromClient::web_lock_granted(u64 request_id)
{
    // A lock granted to a request whose environment went away meanwhile is given back at once.
    if (!Web::WebLocks::deliver_lock_event(Web::WebLocks::LockEvent::Granted, request_id))
        async_did_release_web_lock(request_id);
}

void ConnectionFromClient::web_lock_not_available(u64 request_id)
{
    Web::WebLocks::deliver_lock_event(Web::WebLocks::LockEvent::NotAvailable, request_id);
}

void ConnectionFromClient::web_lock_stolen(u64 request_id)
{
    Web::WebLocks::deliver_lock_event(Web::WebLocks::LockEvent::Stolen, request_id);
}

void ConnectionFromClient::web_lock_request_failed(u64 request_id)
{
    Web::WebLocks::deliver_lock_event(Web::WebLocks::LockEvent::Failed, request_id);
}

void ConnectionFromClient::rtc_transform_init(u64 transform_id, Web::HTML::SerializedTransferRecord options_record)
{
    if (!m_worker_host || !m_worker_host->script_has_run()) {
        // Wait for the worker script to install onrtctransform so the event is not dropped.
        m_pending_transform_inits.set(transform_id, move(options_record));
        return;
    }
    run_transform_init(transform_id, move(options_record));
}

void ConnectionFromClient::rtc_transform_teardown(u64 transform_id)
{
    m_pending_transform_inits.remove(transform_id);

    // The worker's script may hold on to the transformer, but nothing it writes has anywhere to go anymore.
    if (auto transformer = m_transformers.take(transform_id); transformer.has_value())
        (*transformer)->set_write_encoded_data_algorithm(nullptr);
}

void ConnectionFromClient::run_transform_init(u64 transform_id, Web::HTML::SerializedTransferRecord options_record)
{
    if (!m_worker_host)
        return;
    auto global_scope = m_worker_host->global_scope();
    if (!global_scope) {
        dbgln("ConnectionFromClient::rtc_transform_init: no worker global scope yet (transform_id={})", transform_id);
        return;
    }
    auto& realm = Web::HTML::relevant_realm(*global_scope);
    Web::HTML::TemporaryExecutionContext context(realm, Web::HTML::TemporaryExecutionContext::CallbacksEnabled::Yes);

    // Spec step 8.1: deserialize serializedOptions in the worker realm.
    auto deserialized_or_err = Web::HTML::structured_deserialize_with_transfer(options_record, realm);
    if (deserialized_or_err.is_exception()) {
        dbgln("ConnectionFromClient::rtc_transform_init: failed to deserialize options for id={}", transform_id);
        return;
    }
    auto options = deserialized_or_err.release_value().deserialized;

    // Spec step 8.2: create an RTCRtpScriptTransformer with the deserialized options.
    auto transformer_or_err = Web::WebRTC::RTCRtpScriptTransformer::create(realm, options);
    if (transformer_or_err.is_exception()) {
        dbgln("ConnectionFromClient::rtc_transform_init: failed to construct transformer for id={}", transform_id);
        return;
    }
    auto transformer = transformer_or_err.release_value();
    m_transformers.set(transform_id, GC::make_root(transformer));

    auto write_encoded_data = GC::create_function(realm.heap(), GC::captures(NonnullRefPtr { *m_dedicated_worker_thread_link }, transform_id), [](auto& link, auto& transform_id, JS::Value chunk) {
        auto* frame = chunk.is_object() ? Web::Bindings::impl_from<Web::WebRTC::RTCEncodedAudioFrame>(&chunk.as_object()) : nullptr;
        if (!frame) {
            dbgln_if(WEBRTC_DEBUG, "worker: write algorithm got non-frame value (chunk_is_object={}, class={}) for id={}",
                chunk.is_object(),
                chunk.is_object() ? chunk.as_object().class_name() : "n/a"sv,
                transform_id);
            return;
        }
        dbgln_if(WEBRTC_DEBUG, "worker: write algorithm received frame id={}", transform_id);
        auto data = frame->data();
        auto bytes = data->copy_to_byte_buffer(0, data->byte_length()).release_value_but_fixme_should_propagate_errors();
        auto metadata = frame->get_metadata();
        u32 ssrc = metadata.synchronization_source.value_or(0);
        u8 payload_type = metadata.payload_type.value_or(0);
        u32 rtp_timestamp = metadata.rtp_timestamp.value_or(0);
        u16 sequence_number = static_cast<u16>(metadata.sequence_number.value_or(0));
        link->post_to_owner([owner_token = link->owner_token(), transform_id, payload = move(bytes), ssrc, payload_type, rtp_timestamp, sequence_number]() mutable {
            Web::HTML::WorkerAgentParent::did_write_rtc_transform_encoded_audio_frame(owner_token, transform_id, move(payload), ssrc, payload_type, rtp_timestamp, sequence_number);
        });
    });
    transformer->set_write_encoded_data_algorithm(write_encoded_data);

    // Spec step 8: queue a global task on the DOM manipulation task source so the
    // event fires on the worker's own event loop, after any pending script setup
    // (e.g. `self.onrtctransform = ...`) has had a chance to run.
    Web::HTML::queue_global_task(Web::HTML::Task::Source::DOMManipulation, Web::HTML::relevant_global_object(*global_scope),
        GC::create_function(realm.heap(), GC::captures(global_scope, transformer, realm), [](auto& global_scope, auto& transformer, auto& realm) {
            Web::HTML::TemporaryExecutionContext context(realm, Web::HTML::TemporaryExecutionContext::CallbacksEnabled::Yes);
            auto event = Web::WebRTC::RTCTransformEvent::create(Web::HTML::EventNames::rtctransform, transformer,
                Web::HighResolutionTime::current_high_resolution_time(Web::HTML::relevant_global_object(*global_scope)));
            global_scope->dispatch_event(event);
        }));
}

void ConnectionFromClient::rtc_transform_encoded_audio_frame(u64 transform_id, ByteBuffer payload, u32 ssrc, u8 payload_type, u32 rtp_timestamp, u16 sequence_number)
{
    auto entry = m_transformers.get(transform_id);
    if (!entry.has_value()) {
        dbgln_if(WEBRTC_DEBUG, "worker: rtc_transform_encoded_audio_frame for unknown id={} (have {} transformers)", transform_id, m_transformers.size());
        return;
    }
    auto transformer = *entry;
    dbgln_if(WEBRTC_DEBUG, "worker: rtc_transform_encoded_audio_frame id={} ssrc={} seq={} len={}", transform_id, ssrc, sequence_number, payload.size());

    if (!m_worker_host || !m_worker_host->global_scope())
        return;
    auto& realm = Web::HTML::relevant_realm(*m_worker_host->global_scope());
    Web::HTML::TemporaryExecutionContext context(realm, Web::HTML::TemporaryExecutionContext::CallbacksEnabled::Yes);

    auto frame = Web::WebRTC::RTCEncodedAudioFrame::create_from_packet(realm, move(payload), ssrc, payload_type, rtp_timestamp, sequence_number);
    auto wrapped_frame = Web::Bindings::wrap(Web::Bindings::host_defined_wrapper_world(realm), realm, frame);
    if (auto result = transformer->enqueue_encoded_frame(wrapped_frame); result.is_exception())
        dbgln_if(WEBRTC_DEBUG, "rtc_transform_encoded_audio_frame: enqueue failed for transform_id={}", transform_id);
}

}
