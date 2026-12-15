/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Base64.h>
#include <LibGC/Heap.h>
#include <LibJS/Runtime/PrimitiveString.h>
#include <LibWeb/Bindings/WrapperWorld.h>
#include <LibWeb/HTML/Scripting/Environments.h>
#include <LibWeb/HTML/Scripting/TemporaryExecutionContext.h>
#include <LibWeb/HTML/Window.h>
#include <LibWeb/Push/PushManager.h>
#include <LibWeb/Push/PushSubscription.h>
#include <LibWeb/WebIDL/AbstractOperations.h>
#include <LibWeb/WebIDL/DOMException.h>

namespace Web::Push {

GC_DEFINE_ALLOCATOR(PushManager);

GC::Ref<PushManager> PushManager::create(ServiceWorker::Registration const& registration)
{
    return GC::Heap::the().allocate<PushManager>(registration);
}

PushManager::PushManager(ServiceWorker::Registration const& registration)
    : m_registration(registration)
{
}

// https://w3c.github.io/push-api/#dom-pushmanager-supportedcontentencodings
Vector<String> PushManager::supported_content_encodings()
{
    return { "aes128gcm"_string };
}

static GC::Ref<WebIDL::DOMException> exception_named(StringView name, Utf16String const& message)
{
    return WebIDL::DOMException::create(FlyString::from_utf8_without_validation(name.bytes()), message);
}

// The notifications permission of the origin, as the Notification interface of the running script's global reads it.
static Optional<String> notifications_permission(JS::Realm& realm)
{
    auto constructor = realm.global_object().get(JS::PropertyKey { "Notification"_utf16_fly_string });
    if (constructor.is_error() || !constructor.value().is_function())
        return {};
    auto permission = constructor.value().as_function().get(JS::PropertyKey { "permission"_utf16_fly_string });
    if (permission.is_error() || !permission.value().is_string())
        return {};
    return permission.value().as_string().utf16_string().to_utf8();
}

void PushManager::request(JS::Realm& realm, ServiceWorker::Registration const& registration, Page::PushSubscriptionAction action, ByteBuffer application_server_key, GC::Ref<WebIDL::Promise> promise)
{
    // FIXME: A service worker's global reaches the UI process once background service workers run.
    auto* window = HTML::window_from_global_object(realm.global_object());
    if (!window) {
        WebIDL::reject_promise(realm, promise, exception_named("NotSupportedError"sv, "Push is only available in a window for now"_utf16));
        return;
    }
    auto callback = GC::create_function(GC::Heap::the(), GC::captures(realm, promise, NonnullRefPtr { registration }, action), [](auto& realm, auto& promise, auto& registration, auto& action, Page::PushSubscriptionResult result) {
        HTML::TemporaryExecutionContext context { realm, HTML::TemporaryExecutionContext::CallbacksEnabled::Yes };
        if (!result.error.is_empty()) {
            auto message = result.error == "NotAllowedError"sv ? "Push messages are not allowed"_utf16 : "The push service did not complete the request"_utf16;
            WebIDL::reject_promise(realm, promise, exception_named(result.error, message));
            return;
        }
        if (action == Page::PushSubscriptionAction::Unsubscribe) {
            WebIDL::resolve_promise(realm, promise, JS::Value(true));
            return;
        }
        if (!result.endpoint.has_value()) {
            WebIDL::resolve_promise(realm, promise, JS::js_null());
            return;
        }
        WebIDL::resolve_promise(realm, promise, Bindings::wrap(Bindings::host_defined_wrapper_world(realm), realm, PushSubscription::create(realm, registration, result)));
    });
    window->page().request_push_subscription(window->associated_document().id(), action, registration.scope_url(), move(application_server_key), callback);
}

// https://w3c.github.io/push-api/#dom-pushmanager-subscribe
GC::Ref<WebIDL::Promise> PushManager::subscribe(PushSubscriptionOptionsInit const& options)
{
    auto& realm = HTML::current_settings_object().realm();

    // 2. If the options argument has a userVisibleOnly value set to false and the user agent requires it to be true,
    //    return a promise rejected with a "NotAllowedError" DOMException.
    // NB: The browser shows what a site sends as a notification, so a site cannot subscribe to silent messages.
    if (!options.user_visible_only)
        return WebIDL::create_rejected_promise(realm, exception_named("NotAllowedError"sv, "Push subscriptions must set userVisibleOnly to true"_utf16));

    // 3. If the options argument includes a non-null value for the applicationServerKey attribute, run the following
    //    substeps:
    ByteBuffer application_server_key;
    if (!options.application_server_key.has<Empty>()) {
        // 1. If applicationServerKey is a DOMString, set its value to an ArrayBuffer containing the sequence of octets
        //    that result from decoding applicationServerKey using the base64url encoding. If decoding fails, return a
        //    promise rejected with an "InvalidCharacterError" DOMException.
        auto key = options.application_server_key.visit(
            [](Utf16String const& text) -> ErrorOr<ByteBuffer> {
                // NB: Sites write the key with or without padding and sometimes in plain base64, as other browsers accept.
                auto utf8 = text.to_utf8();
                auto trimmed = utf8.bytes_as_string_view().trim("="sv, TrimMode::Right);
                if (auto decoded = decode_base64url(trimmed); !decoded.is_error())
                    return decoded;
                return decode_base64(utf8.bytes_as_string_view());
            },
            [](Empty) -> ErrorOr<ByteBuffer> { return ByteBuffer {}; },
            [](auto const& buffer_source) -> ErrorOr<ByteBuffer> {
                return WebIDL::get_buffer_source_copy(*buffer_source);
            });
        if (key.is_error())
            return WebIDL::create_rejected_promise(realm, exception_named("InvalidCharacterError"sv, "The applicationServerKey is not valid base64url"_utf16));
        application_server_key = key.release_value();

        // 2. Ensure that applicationServerKey describes a valid point on the P-256 curve. If its value is invalid, return
        //    a promise rejected with an "InvalidAccessError" DOMException.
        if (application_server_key.size() != 65 || application_server_key[0] != 0x04)
            return WebIDL::create_rejected_promise(realm, exception_named("InvalidAccessError"sv, "The applicationServerKey is not a P-256 public key"_utf16));
    }

    // 5. If the subscription's service worker registration has no active worker, reject with an "InvalidStateError".
    if (!m_registration->active_worker())
        return WebIDL::create_rejected_promise(realm, exception_named("InvalidStateError"sv, "The registration has no active worker"_utf16));

    // 7. Request permission to use the Push API. If not granted, reject with a "NotAllowedError" DOMException.
    // NB: The permission is that of notifications, which the site asks for with Notification.requestPermission().
    if (notifications_permission(realm) != "granted"sv)
        return WebIDL::create_rejected_promise(realm, exception_named("NotAllowedError"sv, "Notifications are not permitted"_utf16));

    auto promise = WebIDL::create_promise(realm);
    request(realm, *m_registration, Page::PushSubscriptionAction::Subscribe, move(application_server_key), promise);
    return promise;
}

// https://w3c.github.io/push-api/#dom-pushmanager-getsubscription
GC::Ref<WebIDL::Promise> PushManager::get_subscription()
{
    auto& realm = HTML::current_settings_object().realm();
    auto promise = WebIDL::create_promise(realm);
    request(realm, *m_registration, Page::PushSubscriptionAction::Get, {}, promise);
    return promise;
}

// https://w3c.github.io/push-api/#dom-pushmanager-permissionstate
GC::Ref<WebIDL::Promise> PushManager::permission_state(PushSubscriptionOptionsInit const&)
{
    auto& realm = HTML::current_settings_object().realm();
    auto permission = notifications_permission(realm);
    auto state = permission == "granted"sv ? "granted"sv : permission == "denied"sv ? "denied"sv
                                                                                    : "prompt"sv;
    return WebIDL::create_resolved_promise(realm, JS::PrimitiveString::create(realm.vm(), Utf16String::from_utf8_without_validation(state.bytes())));
}

}
