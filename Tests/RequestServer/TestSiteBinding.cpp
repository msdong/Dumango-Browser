/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibCore/EventLoop.h>
#include <LibCore/Socket.h>
#include <LibCore/System.h>
#include <LibCore/TCPServer.h>
#include <LibCore/Timer.h>
#include <LibHTTP/Cache/CacheEntry.h>
#include <LibHTTP/Cache/CacheRequest.h>
#include <LibHTTP/Cache/DiskCache.h>
#include <LibHTTP/Cache/Utilities.h>
#include <LibHTTP/NetworkIsolationKey.h>
#include <LibIPC/Transport.h>
#include <LibTest/TemporaryDirectory.h>
#include <LibTest/TestCase.h>
#include <LibURL/Parser.h>
#include <RequestServer/CURL.h>
#include <RequestServer/ConnectionFromClient.h>
#include <RequestServer/ControlConnectionFromClient.h>
#include <RequestServer/ResourceSubstitutionMap.h>

namespace {

enum class Navigation {
    None,
    TopLevel,
    CrossSiteTopLevel,
    Subframe,
};

HTTP::NetworkIsolationKey key(StringView top_level_site, Optional<StringView> frame_site, Navigation navigation = Navigation::None)
{
    return HTTP::NetworkIsolationKey {
        .top_level_site = Utf16String::from_utf8(top_level_site),
        .frame_site = frame_site.map([](auto site) { return Utf16String::from_utf8(site); }),
        .is_subframe_document = navigation == Navigation::Subframe,
        .is_cross_site_main_frame_navigation = navigation == Navigation::CrossSiteTopLevel,
    };
}

struct TestServer {
    TestServer()
    {
        static bool libcurl_initialized = [] {
            MUST(RequestServer::initialize_libcurl());
            return true;
        }();
        (void)libcurl_initialized;

        static Test::TemporaryDirectory const cache_root { "TestSiteBinding"sv };
        disk_cache = MUST(HTTP::DiskCache::create(HTTP::DiskCache::Mode::Testing, cache_root.path()));

        auto control_pair = MUST(IPC::Transport::create_paired());
        control_remote_transport = MUST(control_pair.remote_handle.create_transport());
        control_connection = RequestServer::ControlConnectionFromClient::construct(
            move(control_pair.local), connections, request_transfer_leases, Optional<HTTP::DiskCache&> {});

        auto pair = MUST(IPC::Transport::create_paired());
        remote_transport = MUST(pair.remote_handle.create_transport());
        connection = RequestServer::ConnectionFromClient::construct(
            move(pair.local), RequestServer::IsPrivate::No, RequestServer::SiteBinding::Bound,
            connections, request_transfer_leases, *disk_cache);
    }

    ~TestServer()
    {
        if (connection->is_open())
            connection->shutdown();
        if (control_connection->is_open())
            control_connection->shutdown();
    }

    void bind_to_site(StringView top_level_site, Optional<StringView> frame_site)
    {
        auto message = make<Messages::RequestServerControl::BindClientToSite>(
            connection->client_id(), Utf16String::from_utf8(top_level_site), frame_site.map([](auto site) { return Utf16String::from_utf8(site); }));
        auto response = MUST(static_cast<RequestServerControlEndpoint::Stub&>(*control_connection).handle(move(message)));
        VERIFY(response);
    }

    void start_request(u64 request_id, StringView url, HTTP::NetworkIsolationKey const& network_isolation_key, Vector<HTTP::Header> headers = {}, bool create_transfer_lease = false)
    {
        auto message = make<Messages::RequestServer::StartRequest>(
            request_id, ByteString { "GET" }, URL::Parser::basic_parse(url).release_value(), move(headers), ByteBuffer {},
            HTTP::CacheMode::NoStore, network_isolation_key, HTTP::Cookie::IncludeCredentials::No, create_transfer_lease, Optional<u32> {}, false, 0, HTTP::Cookie::SameSiteContext {});
        VERIFY(!MUST(static_cast<RequestServerEndpoint::Stub&>(*connection).handle(move(message))));
    }

#if !defined(AK_OS_WINDOWS)
    // What the client of a request received: its header fields, the bytes of its body and how it ended.
    struct Received {
        Optional<Vector<HTTP::Header>> headers;
        ByteBuffer body;
        Optional<u64> total_size;
        Optional<Requests::NetworkError> network_error;
        int body_fd { -1 };
    };

    void read_body(Received& received)
    {
        if (received.body_fd < 0)
            return;
        u8 buffer[4096];
        while (true) {
            auto result = Core::System::read(received.body_fd, { buffer, sizeof(buffer) });
            if (result.is_error() || result.value() == 0)
                return;
            received.body.append(buffer, result.value());
        }
    }

    // Runs the event loop until the condition holds for what the client of the request received.
    void receive(u64 request_id, Received& received, Function<bool(Received const&)> until)
    {
        auto wake_timer = Core::Timer::create_repeating(AK::Duration::from_milliseconds(10), [] { });
        wake_timer->start();

        event_loop.spin_until([&] {
            (void)remote_transport->read_as_many_messages_as_possible_without_blocking([&](auto&& raw_message) {
                auto message = MUST(RequestClientEndpoint::decode_message(raw_message.bytes.bytes(), raw_message.attachments));
                if (message->message_id() == Messages::RequestClient::RequestStarted::static_message_id()) {
                    auto& started = static_cast<Messages::RequestClient::RequestStarted&>(*message);
                    if (started.request_id() == request_id) {
                        received.body_fd = started.fd().take_fd();
                        MUST(Core::System::set_socket_blocking(received.body_fd, false));
                    }
                } else if (message->message_id() == Messages::RequestClient::HeadersBecameAvailable::static_message_id()) {
                    auto& headers = static_cast<Messages::RequestClient::HeadersBecameAvailable&>(*message);
                    if (headers.request_id() == request_id && !received.headers.has_value())
                        received.headers = headers.response_headers();
                } else if (message->message_id() == Messages::RequestClient::RequestFinished::static_message_id()) {
                    auto& finished = static_cast<Messages::RequestClient::RequestFinished&>(*message);
                    if (finished.request_id() == request_id) {
                        received.total_size = finished.total_size();
                        received.network_error = finished.network_error();
                    }
                }
            });
            read_body(received);
            return until(received);
        });
    }
#endif

    // Runs the event loop until RequestServer reports the request as finished, and returns its network error.
    Optional<Requests::NetworkError> wait_for_request_finished(u64 request_id)
    {
        // The client transport is not part of the event loop here, so keep the loop from sleeping until it has news.
        auto wake_timer = Core::Timer::create_repeating(AK::Duration::from_milliseconds(10), [] { });
        wake_timer->start();

        Optional<Optional<Requests::NetworkError>> network_error;
        event_loop.spin_until([&] {
            (void)remote_transport->read_as_many_messages_as_possible_without_blocking([&](auto&& raw_message) {
                auto message = MUST(RequestClientEndpoint::decode_message(raw_message.bytes.bytes(), raw_message.attachments));
                if (message->message_id() != Messages::RequestClient::RequestFinished::static_message_id())
                    return;
                auto& finished = static_cast<Messages::RequestClient::RequestFinished&>(*message);
                if (finished.request_id() == request_id)
                    network_error = finished.network_error();
            });
            return network_error.has_value();
        });
        return network_error.release_value();
    }

    void store_response(URL::URL const& url, HTTP::NetworkIsolationKey const& network_isolation_key)
    {
        struct StoringRequest final : public HTTP::CacheRequest {
            virtual bool is_revalidation_request() const override { return false; }
            virtual void notify_request_unblocked(Badge<HTTP::DiskCache>) override { }
            virtual Optional<MonotonicTime> last_activity_time() const override { return {}; }
        } request;
        auto request_headers = HTTP::HeaderList::create({ { HTTP::TEST_CACHE_ENABLED_HEADER, "1"sv } });
        auto response_headers = HTTP::HeaderList::create({ { "Cache-Control"sv, "max-age=60"sv } });
        auto entry = disk_cache->create_entry(request, network_isolation_key.disk_cache_partition(HTTP::Cookie::IncludeCredentials::Yes).release_value(), url, "GET"sv, *request_headers, UnixDateTime::now());
        auto& writer = entry.get<Optional<HTTP::CacheEntryWriter&>>().value();
        MUST(writer.write_status_and_reason(200, "OK"_string, *request_headers, *response_headers));
        MUST(writer.write_data("hello"sv.bytes()));
        MUST(writer.flush(request_headers));
    }

    Vector<u32> find_fresh_responses(HTTP::NetworkIsolationKey const& network_isolation_key, Vector<URL::URL> urls, HTTP::Cookie::IncludeCredentials include_credentials = HTTP::Cookie::IncludeCredentials::Yes)
    {
        static u64 next_lookup_id = 0;
        auto lookup_id = next_lookup_id++;
        auto message = make<Messages::RequestServer::FindFreshResponses>(lookup_id, network_isolation_key, include_credentials, move(urls));
        VERIFY(!MUST(static_cast<RequestServerEndpoint::Stub&>(*connection).handle(move(message))));

        auto wake_timer = Core::Timer::create_repeating(AK::Duration::from_milliseconds(10), [] { });
        wake_timer->start();
        Optional<Vector<u32>> indices;
        event_loop.spin_until([&] {
            (void)remote_transport->read_as_many_messages_as_possible_without_blocking([&](auto&& raw_message) {
                auto message = MUST(RequestClientEndpoint::decode_message(raw_message.bytes.bytes(), raw_message.attachments));
                if (message->message_id() != Messages::RequestClient::FreshResponsesFound::static_message_id())
                    return;
                auto& found = static_cast<Messages::RequestClient::FreshResponsesFound&>(*message);
                if (found.lookup_id() == lookup_id)
                    indices = found.url_indices();
            });
            return indices.has_value();
        });
        return indices.release_value();
    }

    Core::EventLoop event_loop;
    RequestServer::ConnectionFromClient::ConnectionMap connections;
    RequestServer::ConnectionFromClient::RequestTransferLeaseMap request_transfer_leases;
    Optional<HTTP::DiskCache> disk_cache;
    OwnPtr<IPC::Transport> control_remote_transport;
    RefPtr<RequestServer::ControlConnectionFromClient> control_connection;
    OwnPtr<IPC::Transport> remote_transport;
    RefPtr<RequestServer::ConnectionFromClient> connection;
};

}

TEST_CASE(bound_client_uses_only_the_network_isolation_keys_of_its_sites)
{
    TestServer server;
    u64 request_id = 0;

    // NB: Port 2 has no listener, so a request the client may make fails to connect, and one it may not make fails
    //     before that.
    auto can_use_key = [&](HTTP::NetworkIsolationKey const& network_isolation_key) {
        server.start_request(++request_id, "http://localhost:2/"sv, network_isolation_key);
        return server.wait_for_request_finished(request_id) == Requests::NetworkError::UnableToConnect;
    };

    EXPECT(!can_use_key(key("https://a.example"sv, "https://a.example"sv)));

    server.bind_to_site("https://a.example"sv, "https://a.example"sv);
    EXPECT(can_use_key(key("https://a.example"sv, "https://a.example"sv)));

    // Neither another top-level site nor another frame site under the bound one is reachable.
    EXPECT(!can_use_key(key("https://b.example"sv, "https://b.example"sv)));
    EXPECT(!can_use_key(key("https://b.example"sv, "https://a.example"sv)));
    EXPECT(!can_use_key(key("https://a.example"sv, "https://b.example"sv)));

    server.bind_to_site("https://a.example"sv, "https://b.example"sv);
    EXPECT(can_use_key(key("https://a.example"sv, "https://b.example"sv)));
}

TEST_CASE(bound_client_finds_cached_responses_only_in_the_partitions_of_its_sites)
{
    TestServer server;
    auto stored_url = URL::Parser::basic_parse("https://a.example/font.woff2"sv).release_value();
    auto unknown_url = URL::Parser::basic_parse("https://a.example/unknown.woff2"sv).release_value();
    auto key_of_a = key("https://a.example"sv, "https://a.example"sv);
    auto key_of_b = key("https://b.example"sv, "https://b.example"sv);
    server.store_response(stored_url, key_of_a);
    server.store_response(stored_url, key_of_b);

    EXPECT(server.find_fresh_responses(key_of_a, { stored_url }).is_empty());

    server.bind_to_site("https://a.example"sv, "https://a.example"sv);
    EXPECT_EQ(server.find_fresh_responses(key_of_a, { unknown_url, stored_url }), (Vector<u32> { 1 }));
    EXPECT(server.find_fresh_responses(key_of_a, { stored_url }, HTTP::Cookie::IncludeCredentials::No).is_empty());
    EXPECT(server.find_fresh_responses(key_of_b, { stored_url }).is_empty());

    // Neither do the keys of navigations, which a client may request with, reveal anything.
    EXPECT(server.find_fresh_responses(key("https://b.example"sv, "https://b.example"sv, Navigation::CrossSiteTopLevel), { stored_url }).is_empty());
}

TEST_CASE(bound_client_requests_only_for_its_sites)
{
    TestServer server;
    server.bind_to_site("http://localhost"sv, "http://localhost"sv);

    // NB: Port 2 has no listener. Port 1 would fail the bad-port check before reaching the network.
    server.start_request(1, "http://localhost:2/"sv, key("http://localhost"sv, "http://localhost"sv));
    EXPECT(server.wait_for_request_finished(1) == Requests::NetworkError::UnableToConnect);

    // A subresource request for a site the client is not bound to is refused.
    server.start_request(2, "http://localhost:2/"sv, key("https://b.example"sv, "https://c.example"sv));
    EXPECT(server.wait_for_request_finished(2) == Requests::NetworkError::Unknown);

    // A cross-site navigation request may be made for the site of its URL, as the process of the navigating document
    // makes it.
    server.start_request(3, "http://127.0.0.1:2/"sv, key("http://127.0.0.1"sv, "http://127.0.0.1"sv, Navigation::CrossSiteTopLevel));
    EXPECT(server.wait_for_request_finished(3) == Requests::NetworkError::UnableToConnect);

    // ...but a key without the cross-site flag, which the site's own documents use for their subresources, is refused.
    server.start_request(6, "http://127.0.0.1:2/"sv, key("http://127.0.0.1"sv, "http://127.0.0.1"sv, Navigation::TopLevel));
    EXPECT(server.wait_for_request_finished(6) == Requests::NetworkError::Unknown);

    // A child navigable's navigation request may be made under a bound top-level site, for the site of its URL.
    server.start_request(4, "http://127.0.0.1:2/"sv, key("http://localhost"sv, "http://127.0.0.1"sv, Navigation::Subframe));
    EXPECT(server.wait_for_request_finished(4) == Requests::NetworkError::UnableToConnect);

    // ...but not under a top-level site the client is not bound to.
    server.start_request(5, "http://127.0.0.1:2/"sv, key("https://b.example"sv, "http://127.0.0.1"sv, Navigation::Subframe));
    EXPECT(server.wait_for_request_finished(5) == Requests::NetworkError::Unknown);
}

// NB: The client end of a response body is read as a pipe here, as on Linux and macOS.
#if !defined(AK_OS_WINDOWS)

namespace {

// Answers every request with the same response.
class ResponseServer {
public:
    explicit ResponseServer(ByteString response)
        : m_response(move(response))
    {
        m_server = MUST(Core::TCPServer::try_create());
        MUST(m_server->listen(IPv4Address { 127, 0, 0, 1 }, 0));
        m_server->on_ready_to_accept = [this] {
            auto socket = MUST(m_server->accept());
            MUST(socket->set_blocking(false));
            m_sockets.append(move(socket));
            auto& connection = *m_sockets.last();
            connection.on_ready_to_read = [this, &connection] {
                auto buffer = MUST(ByteBuffer::create_uninitialized(4096));
                if (MUST(connection.read_some(buffer)).is_empty())
                    return;
                connection.on_ready_to_read = nullptr;
                MUST(connection.set_blocking(true));
                MUST(connection.write_until_depleted(m_response.bytes()));
            };
        };
    }

    ByteString url() const { return ByteString::formatted("http://127.0.0.1:{}/resource", *m_server->local_port()); }

private:
    ByteString m_response;
    RefPtr<Core::TCPServer> m_server;
    Vector<NonnullOwnPtr<Core::TCPSocket>> m_sockets;
};

ByteString response(StringView content_type, StringView body, StringView extra_fields = {})
{
    return ByteString::formatted("HTTP/1.1 200 OK\r\nContent-Type: {}\r\n{}Content-Length: {}\r\nConnection: close\r\n\r\n{}", content_type, extra_fields, body.length(), body);
}

}

TEST_CASE(responses_from_other_sites_are_protected_from_bound_clients)
{
    TestServer server;
    server.bind_to_site("http://localhost"sv, "http://localhost"sv);
    auto const localhost = key("http://localhost"sv, "http://localhost"sv);

    // JSON from another site reaches the client as an empty response that keeps only its type.
    {
        ResponseServer http_server { response("application/json"sv, "{\"token\": \"secret\"}"sv, "X-Secret: 1\r\n"sv) };
        TestServer::Received received;
        server.start_request(1, http_server.url(), localhost);
        server.receive(1, received, [](auto const& received) { return received.total_size.has_value(); });
        EXPECT(received.headers.has_value());
        EXPECT_EQ(received.headers->size(), 1u);
        EXPECT(received.headers->first().name.equals_ignoring_ascii_case("Content-Type"sv));
        EXPECT(received.body.is_empty());
        EXPECT_EQ(*received.total_size, 0u);
        EXPECT(!received.network_error.has_value());
    }

    // An image does, as it may be embedded.
    {
        ResponseServer http_server { response("image/gif"sv, "GIF89a\x01\x00\x01\x00"sv) };
        TestServer::Received received;
        server.start_request(2, http_server.url(), localhost);
        server.receive(2, received, [](auto const& received) { return received.total_size.has_value() && received.body.size() == 10; });
        EXPECT(received.headers.has_value() && !received.headers->is_empty());
        EXPECT_EQ(StringView { received.body.bytes() }, "GIF89a\x01\x00\x01\x00"sv);
    }

    // So does JSON that CORS lets the requesting origin read.
    {
        ResponseServer http_server { response("application/json"sv, "{\"a\": 1}"sv, "Access-Control-Allow-Origin: http://localhost\r\n"sv) };
        TestServer::Received received;
        server.start_request(3, http_server.url(), localhost, { { "Origin"sv, "http://localhost"sv } });
        server.receive(3, received, [](auto const& received) { return received.total_size.has_value() && received.body.size() == 8; });
        EXPECT_EQ(StringView { received.body.bytes() }, "{\"a\": 1}"sv);
    }

    // But not for an origin the client claims without hosting it.
    {
        ResponseServer http_server { response("application/json"sv, "{\"a\": 1}"sv, "Access-Control-Allow-Origin: http://evil.example\r\n"sv) };
        TestServer::Received received;
        server.start_request(4, http_server.url(), localhost, { { "Origin"sv, "http://evil.example"sv } });
        server.receive(4, received, [](auto const& received) { return received.total_size.has_value(); });
        EXPECT(received.body.is_empty());
        EXPECT(!received.network_error.has_value());
    }

    // A response whose Cross-Origin-Resource-Policy forbids it is blocked, image or not.
    {
        ResponseServer http_server { response("image/gif"sv, "GIF89a\x01\x00\x01\x00"sv, "Cross-Origin-Resource-Policy: same-site\r\n"sv) };
        TestServer::Received received;
        server.start_request(5, http_server.url(), localhost);
        server.receive(5, received, [](auto const& received) { return received.total_size.has_value(); });
        EXPECT(received.body.is_empty());
        EXPECT(!received.network_error.has_value());
    }

    // A response from a site the client hosts is not touched.
    {
        server.bind_to_site("http://localhost"sv, "http://127.0.0.1"sv);
        ResponseServer http_server { response("application/json"sv, "{\"a\": 1}"sv) };
        TestServer::Received received;
        server.start_request(6, http_server.url(), localhost);
        server.receive(6, received, [](auto const& received) { return received.total_size.has_value() && received.body.size() == 8; });
        EXPECT_EQ(StringView { received.body.bytes() }, "{\"a\": 1}"sv);
    }
}

TEST_CASE(navigations_to_other_sites_are_held_until_a_client_of_that_site_takes_them)
{
    TestServer server;
    server.bind_to_site("http://localhost"sv, "http://localhost"sv);

    StringBuilder document;
    document.append("<!DOCTYPE html><html><body>"sv);
    for (size_t i = 0; i < 5000; ++i)
        document.append('x');
    auto body = document.to_byte_string();
    ResponseServer http_server { response("text/html"sv, body) };

    TestServer::Received received;
    server.start_request(1, http_server.url(), key("http://localhost"sv, "http://127.0.0.1"sv, Navigation::Subframe), {}, true);

    // The navigating client gets the header fields and the bytes a navigation sniffs.
    server.receive(1, received, [](auto const& received) { return received.headers.has_value() && received.body.size() >= 1445; });
    auto deadline = MonotonicTime::now() + AK::Duration::from_milliseconds(300);
    server.receive(1, received, [&](auto const&) { return MonotonicTime::now() >= deadline; });
    EXPECT_EQ(received.body.size(), 1445u);
    EXPECT(!received.total_size.has_value());

    // Once it hosts the site, the rest follows.
    server.bind_to_site("http://localhost"sv, "http://127.0.0.1"sv);
    server.receive(1, received, [&](auto const& received) { return received.total_size.has_value() && received.body.size() == body.length(); });
    EXPECT_EQ(StringView { received.body.bytes() }, body.view());
}

#endif
