/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/HashTable.h>
#include <AK/RefCounted.h>
#include <LibCore/Timer.h>
#include <LibHTTP/HeaderList.h>
#include <LibRequests/Request.h>
#include <LibRequests/RequestClient.h>
#include <LibWebView/Application.h>
#include <LibWebView/BrowserFetch.h>

namespace WebView {

namespace {

struct FetchState : RefCounted<FetchState> {
    AK_ALLOC_WITH_KMALLOC;

    ByteBuffer body;
    bool ok { false };
    Function<void(Optional<ByteBuffer>)> on_complete;
};

}

// NB: A request lives until it finishes, which nothing else holds it for.
static HashTable<NonnullRefPtr<Requests::Request>>& requests_in_flight()
{
    static HashTable<NonnullRefPtr<Requests::Request>> requests;
    return requests;
}

void fetch_for_browser(URL::URL const& url, size_t maximum_size, Function<void(Optional<ByteBuffer>)> on_complete, ReadonlySpan<BrowserFetchHeader> extra_headers, AK::Duration timeout_duration)
{
    auto client = Application::request_server_client();
    if (client.is_error() || !url.scheme().is_one_of("http"sv, "https"sv)) {
        on_complete({});
        return;
    }
    auto headers = HTTP::HeaderList::create();
    headers->set({ "Accept"sv, "*/*"sv });
    for (auto const& header : extra_headers)
        headers->set({ header.name, header.value });
    auto request = client.value()->start_request("GET"sv, url, {}, *headers, {}, HTTP::CacheMode::NoStore, HTTP::Cookie::IncludeCredentials::No);
    if (!request) {
        on_complete({});
        return;
    }
    requests_in_flight().set(*request);

    auto shared = adopt_ref(*new FetchState);
    shared->on_complete = move(on_complete);
    auto finish = [request = NonnullRefPtr { *request }, shared](bool succeeded) {
        if (!shared->on_complete)
            return;
        auto callback = move(shared->on_complete);
        shared->on_complete = nullptr;
        requests_in_flight().remove(request);
        if (succeeded && shared->ok)
            callback(move(shared->body));
        else
            callback({});
    };
    auto timeout = Core::Timer::create_single_shot(timeout_duration, [request = NonnullRefPtr { *request }] { request->stop(); });
    timeout->start();
    request->set_stop_callback([finish, timeout] { timeout->stop(); finish(false); });
    auto receive = [shared, maximum_size](ReadonlyBytes data) {
        if (shared->body.size() + data.size() > maximum_size || shared->body.try_append(data).is_error())
            shared->ok = false;
    };
    request->set_unbuffered_request_callbacks(
        [shared](NonnullRefPtr<HTTP::HeaderList>, Optional<u32> response_code, Optional<String> const&, Requests::CacheState) {
            shared->ok = response_code == 200u;
        },
        [receive](Requests::ResponseData data) { receive(data.bytes()); },
        [receive](Core::ImmutableBytes data) { receive(data.bytes()); },
        [finish, timeout](u64, Requests::RequestTimingInfo const&, Optional<Requests::NetworkError> network_error) {
            timeout->stop();
            finish(!network_error.has_value());
        });
}

}
