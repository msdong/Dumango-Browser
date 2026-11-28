/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/ByteString.h>
#include <AK/Optional.h>
#include <AK/Utf16String.h>
#include <AK/Vector.h>
#include <LibHTTP/Header.h>
#include <LibURL/URL.h>
#include <LibWeb/Fetch/Infrastructure/HTTP/Requests.h>
#include <LibWeb/Fetch/Infrastructure/HTTP/Responses.h>

namespace Web::ServiceWorker {

// A request a service worker gets in a fetch event, and the response it answers with, as they go between the thread of
// the client and that of the worker. They hold no cells and share nothing with either side.
struct ServiceWorkerFetchRequest {
    ByteString method;
    URL::URL url;
    Vector<HTTP::Header> headers;
    ByteBuffer body;
    Fetch::Infrastructure::Request::Mode mode { Fetch::Infrastructure::Request::Mode::NoCORS };
    Fetch::Infrastructure::Request::CredentialsMode credentials_mode { Fetch::Infrastructure::Request::CredentialsMode::SameOrigin };
    Fetch::Infrastructure::Request::RedirectMode redirect_mode { Fetch::Infrastructure::Request::RedirectMode::Follow };
    Optional<Fetch::Infrastructure::Request::Destination> destination;
    Utf16String client_id;
    Utf16String resulting_client_id;
};

struct ServiceWorkerFetchResponse {
    bool is_network_error { false };
    Fetch::Infrastructure::Response::Type type { Fetch::Infrastructure::Response::Type::Default };
    u16 status { 200 };
    ByteString status_message;
    Vector<HTTP::Header> headers;
    ByteBuffer body;
    Vector<URL::URL> url_list;
};

// No response means that the worker did not call respondWith(), and the request goes to the network.
using ServiceWorkerFetchOutcome = Optional<ServiceWorkerFetchResponse>;

}
