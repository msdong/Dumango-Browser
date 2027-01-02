/*
 * Copyright (c) 2018-2020, Andreas Kling <andreas@ladybird.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/HashMap.h>
#include <LibCore/AnonymousBuffer.h>
#include <LibHTTP/Cache/CacheMode.h>
#include <LibHTTP/Cache/Utilities.h>
#include <LibHTTP/Cookie/IncludeCredentials.h>
#include <LibHTTP/HeaderList.h>
#include <LibHTTP/NetworkIsolationKey.h>
#include <LibIPC/ConnectionToServer.h>
#include <LibRequests/CacheState.h>
#include <LibRequests/ExportedRequest.h>
#include <LibRequests/RequestTimingInfo.h>
#include <LibRequests/RequestTransferLease.h>
#include <LibRequests/WebSocket.h>
#include <LibWebSocket/WebSocket.h>
#include <RequestServer/IsPrivate.h>
#include <RequestServer/RequestClientEndpoint.h>
#include <RequestServer/RequestServerEndpoint.h>

namespace Requests {

class Request;

class RequestClient final
    : public IPC::ConnectionToServer<RequestClientEndpoint, RequestServerEndpoint>
    , public RequestClientEndpoint {
    C_OBJECT_ABSTRACT(RequestClient)

public:
    enum class TransferLease : u8 {
        No,
        Yes,
    };

    enum class CacheMissNotification {
        No,
        Yes,
    };

    explicit RequestClient(NonnullOwnPtr<IPC::Transport>);
    // For a client whose ID the process that connected it already knows, so that no round trip is needed.
    RequestClient(NonnullOwnPtr<IPC::Transport>, int client_id);
    virtual ~RequestClient() override;

    // Best-effort index into the resolved address pool.
    RefPtr<Request> start_request(ByteString const& method, URL::URL const&, HTTP::Cookie::SameSiteContext, Optional<HTTP::HeaderList const&> request_headers = {}, ReadonlyBytes request_body = {}, HTTP::CacheMode = HTTP::CacheMode::Default, HTTP::Cookie::IncludeCredentials = HTTP::Cookie::IncludeCredentials::Yes, TransferLease = TransferLease::No, Optional<u32> address_selection_hint = {}, CacheMissNotification = CacheMissNotification::No, u64 originating_page_id = 0, Optional<HTTP::NetworkIsolationKey> = {});
    RefPtr<Request> adopt_request(int source_client_id, u64 source_request_id, TransferLease = TransferLease::No, Optional<int> owner_client_id = {});

    // Moves a response between RequestServers. The request leaves this client on export; the imported one is a new
    // request of the importing client.
    ErrorOr<ExportedRequest> export_request(Request&);
    RefPtr<Request> import_request(ExportedRequest, TransferLease = TransferLease::No);
    bool stop_request(Badge<Request>, Request&);
    void release_request_transfer_lease(Badge<Request>, Request&, RequestTransferLeaseKey);
    void release_request_transfer_lease(RequestTransferLeaseKey);
    void ensure_connection(URL::URL const&, RequestServer::CacheLevel);
    // Calls back with no addresses when the lookup fails or a proxy is configured.
    void resolve_host(ByteString const& host, Function<void(Vector<ByteString>)> on_resolved);

    // Calls back with the indices of the URLs that the disk cache has a fresh response for, without any network access.
    void find_fresh_responses(HTTP::NetworkIsolationKey const&, HTTP::Cookie::IncludeCredentials, Vector<URL::URL> const&, Function<void(Vector<u32>)> on_found);

    // TURN over TCP or TLS for a WebRTC helper: each message is one STUN or ChannelData message. on_closed runs once,
    // whether the stream failed to open or closed later, but not after close_turn_stream().
    struct TurnStreamCallbacks {
        Function<void()> on_connected;
        Function<void(ByteBuffer)> on_message;
        Function<void()> on_closed;
    };
    u64 open_turn_stream(ByteString const& host, u16 port, bool tls, TurnStreamCallbacks);
    void send_turn_stream_message(u64 stream_id, ByteBuffer message);
    void close_turn_stream(u64 stream_id);
    int request_server_client_id() const { return m_request_server_client_id; }

    // No other client this process creates has the same epoch, so a request is known by its id and this epoch.
    u64 transport_epoch() const { return m_transport_epoch; }

    RefPtr<WebSocket> websocket_connect(URL::URL const&, Optional<HTTP::NetworkIsolationKey> const&, ByteString const& origin, Vector<ByteString> const& protocols, Vector<ByteString> const& extensions, HTTP::HeaderList const& request_headers, u64 originating_page_id, HTTP::Cookie::SameSiteContext);

    // Stores the data in the HTTP cache, and returns it mapped read-only from the cache's file, or nothing when it wasn't stored.

    Function<void()> on_request_server_died;

private:
    virtual void die() override;
    void fail_work_started_after_connection_loss();
    void fail_outstanding_work();

    virtual void request_requires_network(u64 request_id) override;
    virtual void request_upload_progress(u64 request_id, u64 bytes_sent) override;
    virtual void request_started(u64 request_id, IPC::File) override;
    virtual void request_body_file_available(u64 request_id, IPC::File, u64 offset, u64 size) override;
    virtual void request_cached_body_file_available(u64 request_id, IPC::File, u64 offset, u64 size) override;
    virtual void request_finished(u64 request_id, u64, RequestTimingInfo, Optional<NetworkError>) override;
    virtual void headers_became_available(u64 request_id, URL::URL, Vector<HTTP::Header>, Optional<u32>, Optional<String>, CacheState, ByteString http_version) override;
    virtual void request_transferred(u64 request_id) override;
    virtual void host_resolved(u64 lookup_id, Vector<ByteString> addresses) override;
    virtual void fresh_responses_found(u64 lookup_id, Vector<u32> url_indices) override;

    virtual void websocket_connected(u64 websocket_id) override;
    virtual void websocket_received(u64 websocket_id, bool, ByteBuffer) override;
    virtual void websocket_received_shared(u64 websocket_id, bool, Core::AnonymousBuffer) override;
    virtual void websocket_transmitted(u64 websocket_id, u64 message_byte_count) override;
    virtual void websocket_errored(u64 websocket_id, i32) override;
    virtual void websocket_closed(u64 websocket_id, u16, ByteString, bool) override;
    virtual void websocket_ready_state_changed(u64 websocket_id, u32 ready_state) override;
    virtual void websocket_subprotocol(u64 websocket_id, ByteString subprotocol) override;
    virtual void turn_stream_connected(u64 stream_id) override;
    virtual void turn_stream_received(u64 stream_id, ByteBuffer message) override;
    virtual void turn_stream_closed(u64 stream_id) override;

    HashMap<u64, RefPtr<Request>> m_requests;
    u64 m_next_request_id { 0 };
    int m_request_server_client_id { -1 };
    u64 m_transport_epoch { 0 };
    bool m_has_died { false };
    bool m_failure_is_scheduled { false };

    HashMap<u64, NonnullRefPtr<WebSocket>> m_websockets;
    u64 m_next_websocket_id { 0 };

    HashMap<u64, Function<void(Vector<ByteString>)>> m_host_lookups;
    u64 m_next_host_lookup_id { 0 };
    HashMap<u64, Function<void(Vector<u32>)>> m_fresh_response_lookups;
    u64 m_next_fresh_response_lookup_id { 0 };
    HashMap<u64, TurnStreamCallbacks> m_turn_streams;
    u64 m_next_turn_stream_id { 0 };
};

}
