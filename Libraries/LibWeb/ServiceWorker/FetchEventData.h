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
#include <LibWebCommon/HTML/SerializationRecords.h>
#include <LibWeb/Fetch/Infrastructure/FetchTimingInfo.h>
#include <LibWeb/Fetch/Infrastructure/HTTP/Requests.h>
#include <LibWeb/Fetch/Infrastructure/HTTP/Responses.h>
#include <LibWeb/ServiceWorker/ServiceWorkerBodyPipe.h>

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
    // A body the worker still reads comes through this pipe instead of in body.
    RefPtr<ServiceWorkerBodyPipe> body_pipe;
    // The channel of that pipe: the pipe lets go of it once the body ended, which may be before the client takes it.
    RefPtr<Fetch::Engine::FetchByteChannel> body_channel;
    Vector<URL::URL> url_list;
    // Whether the worker answered with a response its Cache Storage holds.
    bool from_cache_storage { false };
    // Whether the response's body broke after its headers came in; reading the body then fails.
    bool body_failed { false };

    // https://w3c.github.io/ServiceWorker/#handle-fetch (step 23.4.4): what the worker reports as the resource timing of
    // a navigation preload, in its own global object.
    struct PreloadTiming {
        NonnullRefPtr<Fetch::Infrastructure::FetchTimingInfo> timing_info;
        Utf16String requested_url;
        Optional<Fetch::Infrastructure::Response::CacheState> cache_state;
        Fetch::Infrastructure::Response::BodyInfo body_info;
        u16 response_status { 0 };
    };
    Optional<PreloadTiming> preload_timing;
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

// A copy of the resource that shares no string with the original, so that another thread may own it.
WEB_API ServiceWorkerScriptResource isolated_copy(ServiceWorkerScriptResource const&);

// https://w3c.github.io/ServiceWorker/#dfn-script-resource-map: the scripts a service worker imported besides its main
// script, with importScripts() or as modules, which it runs again from here rather than from the network.
struct ServiceWorkerImportedScripts {
    Vector<ServiceWorkerScriptResource> resources;
    // Whether the worker may fetch a script it did not import before: while it is installed, and when the worker was
    // kept by a version of the browser that kept no scripts.
    bool may_fetch_new { true };
};

WEB_API void hand_over_service_worker_imported_scripts(u64 owner_token, ServiceWorkerImportedScripts);
WEB_API Optional<ServiceWorkerImportedScripts> take_service_worker_imported_scripts(u64 owner_token);

// https://w3c.github.io/ServiceWorker/#clients-interface: what the Clients object of a worker asks of the thread of the
// client that runs it, which knows the clients of the worker's registration, and the answer it gets.
struct ServiceWorkerClientsCommand {
    enum class Operation : u8 {
        Claim,
        MatchAll,
        Get,
        // https://w3c.github.io/ServiceWorker/#dom-serviceworkerregistration-update and -unregister, which run as jobs
        // of the client's thread, where the registration is.
        Update,
        Unregister,
        // https://w3c.github.io/ServiceWorker/#dom-client-postmessage-message-options: a message to the client, which
        // the client's thread dispatches at its ServiceWorkerContainer.
        PostMessage,
        // https://w3c.github.io/ServiceWorker/#dom-serviceworkerglobalscope-skipwaiting
        SkipWaiting,
        // https://w3c.github.io/ServiceWorker/#client-focus: focus the window client, which a click on a notification
        // allows.
        Focus,
        // https://w3c.github.io/ServiceWorker/#client-navigate: navigate the window client, which runs until the client's
        // navigable has a new document, so it is answered later, as Update and Unregister are.
        Navigate,
    };
    Operation operation { Operation::MatchAll };
    // For MatchAll: whether clients that the worker does not control are included as well.
    bool include_uncontrolled { false };
    // For Get and PostMessage: the id of the client.
    Utf16String client_id;
    // For PostMessage: the serialized message.
    Vector<u8> message_data;
    // For Navigate: the URL to navigate to.
    Optional<URL::URL> url;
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
    // https://w3c.github.io/ServiceWorker/#windowclient-interface: the state of a window client when it was looked up.
    bool visible { false };
    bool focused { false };
    // The serializations of the origins in the ancestor origins list of the client's document, innermost first.
    Vector<String> ancestor_origins;
};

struct ServiceWorkerClientsAnswer {
    // For Claim: false when the worker is not the active worker of its registration, which rejects the promise with
    // an InvalidStateError.
    bool succeeded { false };
    Vector<ServiceWorkerClientInfo> clients;
    // For Update and Unregister: what the job resolved with, or the exception it was rejected with.
    bool result { false };
    Optional<Utf16String> error_name;
    Utf16String error_message;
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

// A message a client posted to a service worker with postMessage(), as it goes to the worker's thread.
// https://w3c.github.io/ServiceWorker/#dom-serviceworker-postmessage-message-options
struct ServiceWorkerMessage {
    // The result of StructuredSerializeWithTransfer() of the message and its transfer list.
    HTML::SerializedTransferRecord serialize_with_transfer_result;
    // The serialization of the origin of the incumbent settings object.
    String origin;
    // The window client that posted the message, which becomes the source of the event.
    Optional<ServiceWorkerClientInfo> source;
    // Whether the message holds a SharedArrayBuffer, which cannot be shared with the worker's agent cluster.
    bool holds_shared_memory { false };
};

// What a functional event brings a service worker: a push message's decrypted data, the notification clicked, or a
// message a client posted.
struct ServiceWorkerEventData {
    Optional<ByteBuffer> push_data;
    Optional<ServiceWorkerNotificationRequest> clicked_notification;
    Optional<ServiceWorkerMessage> message;
};

}
