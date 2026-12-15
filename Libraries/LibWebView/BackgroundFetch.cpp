/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/HashMap.h>
#include <LibCore/EventLoop.h>
#include <LibHTTP/HeaderList.h>
#include <LibRequests/Request.h>
#include <LibRequests/RequestClient.h>
#include <LibURL/Parser.h>
#include <LibWebCommon/Loader/UserAgent.h>
#include <LibWebView/Application.h>
#include <LibWebView/BackgroundFetch.h>

namespace WebView {

static HashMap<u64, NonnullRefPtr<Requests::Request>>& requests_in_flight()
{
    static HashMap<u64, NonnullRefPtr<Requests::Request>> requests;
    return requests;
}

void fetch_in_background(StringView url_string, size_t maximum_size, Function<void(Optional<ByteBuffer>)> callback, Optional<StringView> user_agent)
{
    static u64 next_request_id = 0;
    auto client = Application::request_server_client();
    auto url = URL::Parser::basic_parse(url_string);
    if (client.is_error() || !url.has_value()) {
        callback({});
        return;
    }
    auto headers = HTTP::HeaderList::create();
    headers->set({ "User-Agent"sv, user_agent.value_or(Web::default_user_agent) });
    auto request = client.value()->start_request("GET"sv, *url, {}, *headers, {}, HTTP::CacheMode::NoStore, HTTP::Cookie::IncludeCredentials::No);
    if (!request) {
        callback({});
        return;
    }
    auto request_id = next_request_id++;
    requests_in_flight().set(request_id, *request);
    request->set_buffered_request_finished_callback([request_id, maximum_size, callback = move(callback)](u64, Requests::RequestTimingInfo const&, Optional<Requests::NetworkError> const& network_error, NonnullRefPtr<HTTP::HeaderList>, Optional<u32> response_code, Optional<String>, Requests::CacheState, Core::ImmutableBytes payload) mutable {
        Core::deferred_invoke([request_id] { requests_in_flight().remove(request_id); });
        if (network_error.has_value() || response_code != 200u || payload.bytes().size() > maximum_size) {
            dbgln("Background fetch failed: network error {}, status {}, {} bytes", network_error.has_value() ? to_underlying(*network_error) : -1, response_code.value_or(0), payload.bytes().size());
            callback({});
            return;
        }
        auto body = ByteBuffer::copy(payload.bytes());
        callback(body.is_error() ? Optional<ByteBuffer> {} : body.release_value());
    });
}

}
