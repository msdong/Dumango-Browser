/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibCore/EventLoop.h>
#include <LibCore/Timer.h>
#include <LibHTTP/Cache/DiskCache.h>
#include <LibIPC/Transport.h>
#include <LibURL/Parser.h>
#include <RequestServer/CURL.h>
#include <RequestServer/ConnectionFromClient.h>
#include <RequestServer/ControlConnectionFromClient.h>

// Runs RequestServer's connections within a test, which takes the part of the UI process and of a helper process.
namespace RequestServerHarness {

struct TestServer {
    Core::EventLoop event_loop;
    RequestServer::ConnectionFromClient::ConnectionMap connections;
    RequestServer::ConnectionFromClient::RequestTransferLeaseMap request_transfer_leases;
};

inline void initialize_libcurl()
{
    static bool libcurl_initialized = [] {
        MUST(RequestServer::initialize_libcurl());
        return true;
    }();
    (void)libcurl_initialized;
}

// Waits for the next message on a transport, which must be the only one waiting.
template<typename Endpoint, typename MessageType>
NonnullOwnPtr<MessageType> take_message(IPC::Transport& transport)
{
    transport.wait_until_readable();

    OwnPtr<MessageType> taken_message;
    auto should_shutdown = transport.read_as_many_messages_as_possible_without_blocking([&](auto&& raw_message) {
        auto message = MUST(Endpoint::decode_message(raw_message.bytes.bytes(), raw_message.attachments));
        VERIFY(message->message_id() == MessageType::static_message_id());
        VERIFY(!taken_message);
        taken_message = message.template release_nonnull<MessageType>();
    });
    VERIFY(should_shutdown == IPC::Transport::ShouldShutdown::No);
    VERIFY(taken_message);
    return taken_message.release_nonnull();
}

// The initial socket: the only connection that may answer cookie lookups.
class TestControlConnection {
public:
    explicit TestControlConnection(TestServer& server)
    {
        initialize_libcurl();

        auto pair = MUST(IPC::Transport::create_paired());
        m_remote_transport = MUST(pair.remote_handle.create_transport());
        m_connection = RequestServer::ControlConnectionFromClient::construct(
            move(pair.local), server.connections, server.request_transfer_leases,
            Optional<HTTP::DiskCache&> {});
    }

    ~TestControlConnection()
    {
        if (m_connection->is_open())
            m_connection->shutdown();
    }

    bool is_open() const { return m_connection->is_open(); }

    void retrieve_http_cookie(int client_id, u64 request_id, RequestServer::RequestType request_type, u64 cookie_request_id = 0)
    {
        auto message = make<Messages::RequestServerControl::RetrievedHttpCookie>(client_id, request_id, request_type, cookie_request_id, String {});
        auto response = MUST(static_cast<RequestServerControlEndpoint::Stub&>(*m_connection).handle(move(message)));
        VERIFY(!response);
    }

    void stored_response_cookies_and_hsts_policy(int client_id, u64 request_id, u64 store_request_id)
    {
        auto message = make<Messages::RequestServerControl::StoredResponseCookiesAndHstsPolicy>(client_id, request_id, store_request_id);
        auto response = MUST(static_cast<RequestServerControlEndpoint::Stub&>(*m_connection).handle(move(message)));
        VERIFY(!response);
    }

    void designate_request_adopter(int source_client_id, u64 source_request_id, int adopter_client_id)
    {
        auto designation_id = m_next_designation_id++;
        auto message = make<Messages::RequestServerControl::DesignateRequestAdopter>(designation_id, source_client_id, source_request_id, adopter_client_id);
        auto response = MUST(static_cast<RequestServerControlEndpoint::Stub&>(*m_connection).handle(move(message)));
        VERIFY(!response);

        auto reply = take_message<RequestServerControlClientEndpoint, Messages::RequestServerControlClient::RequestAdopterDesignated>(*m_remote_transport);
        VERIFY(reply->designation_id() == designation_id);
    }

    // Runs the event loop until RequestServer asks the UI process to store a response's cookies and HSTS policy.
    NonnullOwnPtr<Messages::RequestServerControlClient::StoreResponseCookiesAndHstsPolicy> wait_for_storage_request(Core::EventLoop& event_loop)
    {
        // The control transport is not part of the event loop here, so keep the loop from sleeping until it has news.
        auto wake_timer = Core::Timer::create_repeating(AK::Duration::from_milliseconds(10), [] { });
        wake_timer->start();

        OwnPtr<Messages::RequestServerControlClient::StoreResponseCookiesAndHstsPolicy> storage_request;
        event_loop.spin_until([&] {
            (void)m_remote_transport->read_as_many_messages_as_possible_without_blocking([&](auto&& raw_message) {
                auto message = MUST(RequestServerControlClientEndpoint::decode_message(raw_message.bytes.bytes(), raw_message.attachments));
                if (!storage_request && message->message_id() == Messages::RequestServerControlClient::StoreResponseCookiesAndHstsPolicy::static_message_id())
                    storage_request = message.template release_nonnull<Messages::RequestServerControlClient::StoreResponseCookiesAndHstsPolicy>();
            });
            return storage_request != nullptr;
        });
        return storage_request.release_nonnull();
    }

    NonnullOwnPtr<Messages::RequestServerControlClient::RetrieveHttpCookie> wait_for_cookie_request(Core::EventLoop& event_loop)
    {
        auto wake_timer = Core::Timer::create_repeating(AK::Duration::from_milliseconds(10), [] { });
        wake_timer->start();

        OwnPtr<Messages::RequestServerControlClient::RetrieveHttpCookie> cookie_request;
        event_loop.spin_until([&] {
            (void)m_remote_transport->read_as_many_messages_as_possible_without_blocking([&](auto&& raw_message) {
                auto message = MUST(RequestServerControlClientEndpoint::decode_message(raw_message.bytes.bytes(), raw_message.attachments));
                if (!cookie_request && message->message_id() == Messages::RequestServerControlClient::RetrieveHttpCookie::static_message_id())
                    cookie_request = message.template release_nonnull<Messages::RequestServerControlClient::RetrieveHttpCookie>();
            });
            return cookie_request != nullptr;
        });
        return cookie_request.release_nonnull();
    }

    NonnullOwnPtr<Messages::RequestServerControlClient::RetrieveHttpCookie> take_cookie_request()
    {
        return take_message<RequestServerControlClientEndpoint, Messages::RequestServerControlClient::RetrieveHttpCookie>(*m_remote_transport);
    }

private:
    OwnPtr<IPC::Transport> m_remote_transport;
    RefPtr<RequestServer::ControlConnectionFromClient> m_connection;
    u64 m_next_designation_id { 0 };
};

// A data connection, as handed out by the control connection to each helper process.
class TestConnection {
public:
    explicit TestConnection(TestServer& server, RequestServer::SiteBinding site_binding = RequestServer::SiteBinding::Bound, Optional<HTTP::DiskCache&> disk_cache = {})
    {
        initialize_libcurl();

        auto pair = MUST(IPC::Transport::create_paired());
        m_remote_transport = MUST(pair.remote_handle.create_transport());
        m_connection = RequestServer::ConnectionFromClient::construct(
            move(pair.local), RequestServer::IsPrivate::No, site_binding,
            server.connections, server.request_transfer_leases, disk_cache);
    }

    ~TestConnection()
    {
        if (m_connection->is_open())
            m_connection->shutdown();
    }

    int client_id() const { return m_connection->client_id(); }
    bool is_open() const { return m_connection->is_open(); }
    void shutdown() { m_connection->shutdown(); }

    void stop_request(u64 request_id)
    {
        auto message = make<Messages::RequestServer::StopRequest>(request_id);
        auto response = dispatch(move(message));
        VERIFY(response);
    }

    void start_request(u64 request_id, Optional<URL::URL> target_url = {}, ByteString method = "GET"sv, Vector<HTTP::Header> headers = {}, Optional<HTTP::NetworkIsolationKey> network_isolation_key = {})
    {
        auto url = target_url.value_or(URL::Parser::basic_parse("http://localhost"sv).release_value());
        auto message = make<Messages::RequestServer::StartRequest>(request_id, move(method), move(url), move(headers), ByteBuffer {}, HTTP::CacheMode::Default, move(network_isolation_key), HTTP::Cookie::IncludeCredentials::Yes, true, Optional<u32> {}, false, 0, HTTP::Cookie::SameSiteContext {});
        auto response = dispatch(move(message));
        VERIFY(!response);
    }

    void websocket_connect(u64 websocket_id, URL::URL url, ByteString origin = "http://localhost"sv, Vector<ByteString> protocols = {}, Vector<HTTP::Header> headers = {})
    {
        auto message = make<Messages::RequestServer::WebsocketConnect>(websocket_id, move(url), Optional<HTTP::NetworkIsolationKey> {}, move(origin), move(protocols), Vector<ByteString> {}, move(headers), 0, HTTP::Cookie::SameSiteContext {});
        auto response = dispatch(move(message));
        VERIFY(!response);
    }

    template<typename MessageType>
    NonnullOwnPtr<MessageType> take_client_message()
    {
        OwnPtr<MessageType> result;
        while (!result) {
            m_remote_transport->wait_until_readable();
            read_client_messages(result);
        }
        return result.release_nonnull();
    }

    // Keep the event loop running for requests that reach the network.
    template<typename MessageType>
    NonnullOwnPtr<MessageType> take_client_message(Core::EventLoop& event_loop)
    {
        // The client transport is outside the event loop, so prevent the loop from sleeping.
        auto wake_timer = Core::Timer::create_repeating(AK::Duration::from_milliseconds(10), [] { });
        wake_timer->start();

        OwnPtr<MessageType> result;
        event_loop.spin_until([&] {
            read_client_messages(result);
            return result != nullptr;
        });
        return result.release_nonnull();
    }

    Optional<Requests::NetworkError> take_request_finished_error(u64 request_id)
    {
        auto request_finished = take_client_message<Messages::RequestClient::RequestFinished>();
        VERIFY(request_finished->request_id() == request_id);
        return request_finished->network_error();
    }

    void ensure_connection(u64 request_id, URL::URL url)
    {
        auto message = make<Messages::RequestServer::EnsureConnection>(request_id, move(url), RequestServer::CacheLevel::CreateConnection);
        auto response = dispatch(move(message));
        VERIFY(!response);
    }

    void adopt_request(int source_client_id, u64 source_request_id, u64 target_request_id, bool preserve_transfer_lease = false, Optional<int> owner_client_id = {})
    {
        auto message = make<Messages::RequestServer::AdoptRequest>(source_client_id, source_request_id, target_request_id, preserve_transfer_lease, owner_client_id);
        auto response = dispatch(move(message));
        VERIFY(!response);
    }

private:
    template<typename MessageType>
    void read_client_messages(OwnPtr<MessageType>& result)
    {
        (void)m_remote_transport->read_as_many_messages_as_possible_without_blocking([&](auto&& raw_message) {
            auto message = MUST(RequestClientEndpoint::decode_message(raw_message.bytes.bytes(), raw_message.attachments));
            if (!result && message->message_id() == MessageType::static_message_id())
                result = message.template release_nonnull<MessageType>();
        });
    }

    OwnPtr<IPC::MessageBuffer> dispatch(NonnullOwnPtr<IPC::Message> message)
    {
        return MUST(static_cast<RequestServerEndpoint::Stub&>(*m_connection).handle(move(message)));
    }

    OwnPtr<IPC::Transport> m_remote_transport;
    RefPtr<RequestServer::ConnectionFromClient> m_connection;
};

}
