/*
 * Copyright (c) 2023, Andrew Kaster <akaster@serenityos.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/HashMap.h>
#include <AK/Utf16String.h>
#include <LibGC/Root.h>
#include <LibGC/Weak.h>
#include <LibIPC/ConnectionFromClient.h>
#include <LibJS/Forward.h>
#include <LibWeb/Forward.h>
#include <LibWeb/HTML/Scripting/ScriptAbortHandle.h>
#include <LibWeb/Loader/FileRequest.h>
#include <LibWeb/WebRTC/RTCRtpScriptTransformer.h>
#include <LibWebCommon/Forward.h>
#include <LibWebCommon/HTML/BroadcastChannelMessage.h>
#include <LibWebCommon/HTML/WorkerAgentTypes.h>
#include <WebContent/WebWorkerClientEndpoint.h>
#include <WebContent/WebWorkerServerEndpoint.h>
#include <WebContent/Worker/Forward.h>
#include <LibWeb/ServiceWorker/CacheStorageClient.h>
#include <LibWeb/ServiceWorker/FetchEventData.h>
#include <WebContent/Worker/PageHost.h>

namespace WebWorker {

class ConnectionFromClient final
    : public IPC::ConnectionFromClient<WebWorkerClientEndpoint, WebWorkerServerEndpoint>
    , public Web::ServiceWorker::CacheStorageClient {
    C_OBJECT(ConnectionFromClient);

public:
    virtual ~ConnectionFromClient() override;

    virtual void die() override;

    // Web::ServiceWorker::CacheStorageClient: the caches of the worker, which the browser process keeps in the profile.
    virtual Optional<Web::ServiceWorker::StoredCaches> load_caches(Web::HTML::EnvironmentSettingsObject&) override;
    virtual Vector<Optional<Utf16String>> read_caches(Web::StorageAPI::StorageAreaId, Vector<Utf16String> names) override;
    virtual void did_read_caches(Web::StorageAPI::StorageAreaId, Vector<Optional<Utf16String>> values) override;
    virtual Optional<ByteBuffer> file_system_request(Web::HTML::EnvironmentSettingsObject&, ByteBuffer const&) override;
    virtual void store_cache(Web::StorageAPI::StorageAreaId, Utf16String const& name, Utf16String const& value) override;
    virtual void remove_cache(Web::StorageAPI::StorageAreaId, Utf16String const& name) override;
    virtual void did_lose_peer_during_sync_request() override;

    // Gives the agent of this thread its connections to other processes.
    void set_up_agent_services();

    // Ends the agent of this thread, in order. The connection outlives the heap, as cells in the heap use it until they
    // are gone.
    void shut_down_agent();

    virtual void close_worker() override;

    void request_file(Web::FileRequest);

    DedicatedWorkerThreadLink* dedicated_worker_thread_link() { return m_dedicated_worker_thread_link.ptr(); }
    NonnullRefPtr<Web::HTML::ScriptAbortHandle> script_abort_handle() const { return m_script_abort_handle; }

    PageHost& page_host() { return *m_page_host; }
    PageHost const& page_host() const { return *m_page_host; }

    Web::Compositor::CompositorConnection* compositor_process_connection();

    // Asks the Browser to spawn this worker's MediaServer if it has none, and to connect a client to it.
    ErrorOr<NonnullOwnPtr<IPC::Transport>> request_media_server_transport();
    // Asks the Browser to connect this worker to the ImageDecoder of its process.
    ErrorOr<NonnullOwnPtr<IPC::Transport>> request_image_decoder_transport();

    void rtc_transform_init(u64 transform_id, Web::HTML::SerializedTransferRecord options_record);
    void rtc_transform_teardown(u64 transform_id);
    void rtc_transform_encoded_audio_frame(u64 transform_id, ByteBuffer payload, u32 ssrc, u8 payload_type, u32 rtp_timestamp, u16 sequence_number);

    // Fires a lifecycle event of a service worker, such as install or activate, once its script has run, and reports
    // whether every promise the worker waited for was fulfilled.
    void dispatch_service_worker_event(Utf16FlyString type, Function<void(bool succeeded)> on_done, Optional<Web::ServiceWorker::ServiceWorkerEventData> event_data = {});
    // Fires a fetch event at the service worker of this thread, once its script has run.
    void dispatch_service_worker_fetch(Web::ServiceWorker::ServiceWorkerFetchRequest, Function<void(Web::ServiceWorker::ServiceWorkerFetchOutcome)> on_done);
    // The response of a navigation preload, for the fetch event of the request it was fetched for.
    void deliver_navigation_preload_response(u64 navigation_preload_id, Web::ServiceWorker::ServiceWorkerFetchResponse);
    // The answer of the client to a command of the worker's NavigationPreloadManager.
    void answer_navigation_preload(u64 request_id, Web::ServiceWorker::ServiceWorkerNavigationPreloadAnswer);
    void answer_clients_command(u64 request_id, Web::ServiceWorker::ServiceWorkerClientsAnswer);
    void replace_service_worker_port(Web::HTML::TransferDataEncoder, Utf16String client_id, String client_url);

private:
    ConnectionFromClient(NonnullOwnPtr<IPC::Transport>, RefPtr<DedicatedWorkerThreadLink>);

    Web::Page& page();
    Web::Page const& page() const;

    virtual void connect_to_request_server(IPC::TransportHandle handle, int client_id, Optional<Utf16String> top_level_site) override;
    virtual void simulate_request_server_connection_loss_and_reconnect_for_testing(IPC::TransportHandle replacement_handle, int client_id, Optional<Utf16String> top_level_site) override;
    virtual void set_site_compatibility_data(JsonValue data) override;
    virtual void set_permission_snapshot(Web::Permissions::PermissionSnapshot snapshot) override;
    virtual void set_user_agent(String user_agent) override;
    virtual void set_navigator_compatibility_mode(Web::NavigatorCompatibilityMode mode) override;
    virtual void set_preferred_languages(Vector<String> preferred_languages) override;
    virtual void start_worker(URL::URL url, Web::HTML::WorkerType type, Web::HTML::RequestCredentials credentials, String name, Web::HTML::TransferDataEncoder, Web::HTML::SerializedEnvironmentSettingsObject, Web::HTML::AgentType, URL::Origin origin, Web::HTML::EnvironmentId environment_id, bool has_process_to_itself) override;
    virtual void connect_shared_worker(Web::HTML::TransferDataEncoder, Web::HTML::SerializedEnvironmentSettingsObject) override;
    virtual void handle_file_return(i32 error, Optional<IPC::File> file, i32 request_id) override;
    virtual void blob_url_entry_removed(Utf16String url) override;
    virtual void broadcast_channel_message(Web::HTML::BroadcastChannelMessage message) override;
    virtual void web_lock_granted(u64 request_id) override;
    virtual void web_lock_not_available(u64 request_id) override;
    virtual void web_lock_stolen(u64 request_id) override;
    virtual void web_lock_request_failed(u64 request_id) override;
    virtual void compositor_process_reconnected(u64 compositor_generation) override;

    GC::Root<PageHost> m_page_host;

    void connect_to_compositor();
    bool wait_for_compositor_launch();

    RefPtr<Web::Compositor::CompositorConnection> m_compositor_connection;
    bool m_did_ask_for_compositor_connection { false };
    u64 m_compositor_generation { 0 };
    bool m_compositor_is_launching { false };

    // FIXME: Route console messages to the Browser UI using a ConsoleClient

    HashMap<int, Web::FileRequest> m_requested_files {};
    int last_id { 0 };

    RefPtr<DedicatedWorkerThreadLink> m_dedicated_worker_thread_link;
    HashMap<u64, GC::Root<Web::WebRTC::RTCRtpScriptTransformer>> m_transformers;
    HashMap<u64, Web::HTML::SerializedTransferRecord> m_pending_transform_inits;
    struct PendingServiceWorkerEvent {
        Utf16FlyString type;
        Function<void(bool)> on_done;
        Optional<Web::ServiceWorker::ServiceWorkerEventData> event_data;
    };
    Vector<PendingServiceWorkerEvent> m_pending_service_worker_events;
    struct PendingServiceWorkerFetch {
        Web::ServiceWorker::ServiceWorkerFetchRequest request;
        Function<void(Web::ServiceWorker::ServiceWorkerFetchOutcome)> on_done;
    };
    Vector<PendingServiceWorkerFetch> m_pending_service_worker_fetches;
    // A navigation preload is either a fetch event waiting for its response, or a response that came before its event.
    HashMap<u64, GC::Weak<Web::ServiceWorker::FetchEvent>> m_fetch_events_awaiting_navigation_preload;
    HashMap<u64, Web::ServiceWorker::ServiceWorkerFetchResponse> m_early_navigation_preload_responses;

    void run_transform_init(u64 transform_id, Web::HTML::SerializedTransferRecord options_record);
    void begin_closing();
    void release_agent_state();
    void finish_shutdown();

    RefPtr<WorkerHost> m_worker_host;
    Function<void()> m_request_server_died_callback_for_testing;
    bool m_shutdown_finished { false };
    bool m_was_told_to_close { false };
    bool m_lost_browser_connection { false };
    NonnullRefPtr<Web::HTML::ScriptAbortHandle> m_script_abort_handle;
};

}
