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
#include <LibGC/Forward.h>
#include <LibCore/ImmutableBytes.h>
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
    // The bytes of the request's body, which the client's and the worker's threads share; none for a request without one.
    Optional<Core::ImmutableBytes> body;
    Fetch::Infrastructure::Request::Mode mode { Fetch::Infrastructure::Request::Mode::NoCORS };
    Fetch::Infrastructure::Request::CredentialsMode credentials_mode { Fetch::Infrastructure::Request::CredentialsMode::SameOrigin };
    Fetch::Infrastructure::Request::RedirectMode redirect_mode { Fetch::Infrastructure::Request::RedirectMode::Follow };
    Optional<Fetch::Infrastructure::Request::Destination> destination;
    HTTP::CacheMode cache_mode { HTTP::CacheMode::Default };
    Utf16String client_id;
    Utf16String resulting_client_id;
    // https://w3c.github.io/ServiceWorker/#dom-fetchevent-preloadresponse: not 0 when the client fetches the request
    // as a navigation preload, whose response comes to the worker under this id.
    u64 navigation_preload_id { 0 };
};

struct ServiceWorkerFetchResponse {
    bool is_network_error { false };
    Fetch::Infrastructure::Response::Type type { Fetch::Infrastructure::Response::Type::Default };
    u16 status { 200 };
    ByteString status_message;
    Vector<HTTP::Header> headers;
    ByteBuffer body;
    Vector<URL::URL> url_list;
    // Whether the worker answered with a response its Cache Storage holds.
    bool from_cache_storage { false };
};

// No response means that the worker did not call respondWith(), and the request goes to the network.
using ServiceWorkerFetchOutcome = Optional<ServiceWorkerFetchResponse>;

// https://w3c.github.io/ServiceWorker/#navigationpreloadmanager: what a NavigationPreloadManager in the worker asks of
// the registration, which lives with the client that runs the worker, and the answer it gets.
struct ServiceWorkerNavigationPreloadCommand {
    enum class Operation : u8 {
        Enable,
        Disable,
        SetHeaderValue,
        GetState,
    };
    Operation operation { Operation::GetState };
    ByteString header_value;
};

struct ServiceWorkerNavigationPreloadAnswer {
    // False when the registration has no active worker, which rejects the promise with an InvalidStateError.
    bool succeeded { false };
    bool enabled { false };
    ByteString header_value;
};

// https://w3c.github.io/ServiceWorker/#dfn-script-resource: the response the Update algorithm fetched for the worker's
// script, which the worker runs instead of fetching its script once more. It shares nothing with either thread.
struct ServiceWorkerScriptResource {
    URL::URL url;
    u16 status { 200 };
    ByteString status_message;
    Vector<HTTP::Header> headers;
    Core::ImmutableBytes body;
};

// Hands the script resource to the worker the agent of the owner token runs, whose thread takes it as it starts.
WEB_API void hand_over_service_worker_script_resource(u64 owner_token, ServiceWorkerScriptResource);
WEB_API Optional<ServiceWorkerScriptResource> take_service_worker_script_resource(u64 owner_token);

// https://w3c.github.io/ServiceWorker/#clients-interface: what the Clients object of a worker asks of the thread of the
// client that runs it, which knows the clients of the worker's registration, and the answer it gets.
struct ServiceWorkerClientsCommand {
    enum class Operation : u8 {
        Claim,
        MatchAll,
        Get,
    };
    Operation operation { Operation::MatchAll };
    // For MatchAll: whether clients that the worker does not control are included as well.
    bool include_uncontrolled { false };
    // For Get: the id of the client.
    Utf16String client_id;
};

struct ServiceWorkerClientInfo {
    enum class FrameType : u8 {
        Auxiliary,
        TopLevel,
        Nested,
        None,
    };
    Utf16String id;
    URL::URL url;
    FrameType frame_type { FrameType::TopLevel };
};

struct ServiceWorkerClientsAnswer {
    // For Claim: false when the worker is not the active worker of its registration, which rejects the promise with
    // an InvalidStateError.
    bool succeeded { false };
    Vector<ServiceWorkerClientInfo> clients;
};

// A notification a service worker asks to show, as it goes to the thread of the client that shows it for the worker.
// https://notifications.spec.whatwg.org/#dictdef-notificationoptions, the members the browser shows.
struct ServiceWorkerNotificationRequest {
    GC_HOLDS_NO_CELL_EDGES;
    Utf16String title;
    Utf16String body;
    Utf16String tag;
    Utf16String lang;
    Utf16String dir;
    Optional<URL::URL> icon;
    bool silent { false };
    bool require_interaction { false };
    bool renotify { false };
    // https://notifications.spec.whatwg.org/#dom-notificationoptions-data, serialized as JSON.
    Optional<Utf16String> data_json;
};

// What a functional event brings a service worker: a push message's decrypted data, or the notification clicked.
struct ServiceWorkerEventData {
    Optional<ByteBuffer> push_data;
    Optional<ServiceWorkerNotificationRequest> clicked_notification;
};

}
