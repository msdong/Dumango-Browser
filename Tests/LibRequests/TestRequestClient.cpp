/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibCore/EventLoop.h>
#include <LibIPC/Transport.h>
#include <LibRequests/Request.h>
#include <LibRequests/RequestClient.h>
#include <LibTest/TestCase.h>
#include <LibURL/Parser.h>

namespace {

// A client whose RequestServer end of the connection is held, and never read.
struct ConnectedClient {
    NonnullRefPtr<Requests::RequestClient> client;
    IPC::TransportHandle request_server;
};

}

static ConnectedClient connect_client(int client_id)
{
    auto pair = MUST(IPC::Transport::create_paired());
    auto client = make_ref_counted<Requests::RequestClient>(move(pair.local), client_id);
    return { move(client), move(pair.remote_handle) };
}

static NonnullRefPtr<Requests::Request> start_request(Requests::RequestClient& client)
{
    auto url = URL::Parser::basic_parse("https://example.com/"sv);
    VERIFY(url.has_value());
    auto request = client.start_request("GET"sv, *url, HTTP::Cookie::SameSiteContext {});
    VERIFY(request);
    return request.release_nonnull();
}

TEST_CASE(requests_of_two_clients_with_the_same_id_have_different_transport_epochs)
{
    Core::EventLoop event_loop;

    // RequestServer can give a replacement client the id of the client it replaces.
    auto first = connect_client(1);
    auto replacement = connect_client(1);
    auto other = connect_client(2);

    auto first_request = start_request(*first.client);
    auto replacement_request = start_request(*replacement.client);
    EXPECT_EQ(first_request->id(), replacement_request->id());

    EXPECT_EQ(first_request->transport_epoch(), first.client->transport_epoch());
    EXPECT_EQ(replacement_request->transport_epoch(), replacement.client->transport_epoch());
    EXPECT_NE(first.client->transport_epoch(), replacement.client->transport_epoch());
    EXPECT_NE(other.client->transport_epoch(), first.client->transport_epoch());
    EXPECT_NE(other.client->transport_epoch(), replacement.client->transport_epoch());
}

TEST_CASE(a_request_keeps_its_transport_epoch_once_its_client_is_gone)
{
    Core::EventLoop event_loop;

    RefPtr<Requests::Request> request;
    u64 epoch = 0;
    {
        auto connected = connect_client(1);
        epoch = connected.client->transport_epoch();
        request = start_request(*connected.client);
    }
    EXPECT_EQ(request->transport_epoch(), epoch);
}

// Whoever holds a client learns that its RequestServer is gone a turn of the event loop later. A request started in
// between has to fail like the ones before it, or a page would wait for it forever.
TEST_CASE(requests_fail_whether_started_before_or_after_the_connection_is_lost)
{
    Core::EventLoop event_loop;
    auto connected = connect_client(1);

    Vector<Requests::NetworkError> errors;
    auto collect_error = [&](Requests::Request& request, Function<void()> then = {}) {
        request.set_buffered_request_finished_callback([&errors, then = move(then)](auto, auto const&, auto const& error, auto const&, auto, auto const&, auto, auto) {
            VERIFY(error.has_value());
            errors.append(*error);
            if (then)
                then();
        });
    };

    RefPtr<Requests::Request> request_started_by_callback;
    auto first = start_request(*connected.client);
    collect_error(*first, [&] {
        request_started_by_callback = start_request(*connected.client);
        collect_error(*request_started_by_callback);
    });
    auto second = start_request(*connected.client);
    collect_error(*second);

    connected.client->shutdown();
    EXPECT_EQ(errors.size(), 2u);

    auto late = start_request(*connected.client);
    collect_error(*late);

    bool host_lookup_failed = false;
    connected.client->resolve_host("example.com"sv, [&](auto addresses) { host_lookup_failed = addresses.is_empty(); });

    event_loop.spin_until([&] { return errors.size() == 4 && host_lookup_failed; });
    for (auto error : errors)
        EXPECT_EQ(error, Requests::NetworkError::RequestServerDied);
}
