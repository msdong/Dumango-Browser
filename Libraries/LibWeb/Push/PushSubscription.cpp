/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Base64.h>
#include <LibGC/Heap.h>
#include <LibJS/Runtime/Object.h>
#include <LibJS/Runtime/PrimitiveString.h>
#include <LibWeb/HTML/Scripting/Environments.h>
#include <LibWeb/Push/PushManager.h>
#include <LibWeb/Push/PushSubscription.h>
#include <LibWeb/Push/PushSubscriptionOptions.h>

namespace Web::Push {

GC_DEFINE_ALLOCATOR(PushSubscription);
GC_DEFINE_ALLOCATOR(PushSubscriptionOptions);

GC::Ref<PushSubscriptionOptions> PushSubscriptionOptions::create(JS::Realm& realm, ByteBuffer const& application_server_key)
{
    auto options = GC::Heap::the().allocate<PushSubscriptionOptions>();
    if (!application_server_key.is_empty())
        options->m_application_server_key = JS::ArrayBuffer::create(realm, MUST(ByteBuffer::copy(application_server_key)));
    return options;
}

void PushSubscriptionOptions::visit_edges(JS::Cell::Visitor& visitor)
{
    Base::visit_edges(visitor);
    visitor.visit(m_application_server_key);
}

GC::Ref<PushSubscription> PushSubscription::create(JS::Realm& realm, ServiceWorker::Registration const& registration, Page::PushSubscriptionResult const& result)
{
    auto subscription = GC::Heap::the().allocate<PushSubscription>(registration);
    subscription->m_endpoint = *result.endpoint;
    subscription->m_public_key = MUST(ByteBuffer::copy(result.public_key));
    subscription->m_auth_secret = MUST(ByteBuffer::copy(result.auth_secret));
    subscription->m_options = PushSubscriptionOptions::create(realm, result.application_server_key);
    subscription->m_public_key_buffer = JS::ArrayBuffer::create(realm, MUST(ByteBuffer::copy(result.public_key)));
    subscription->m_auth_secret_buffer = JS::ArrayBuffer::create(realm, MUST(ByteBuffer::copy(result.auth_secret)));
    return subscription;
}

PushSubscription::PushSubscription(ServiceWorker::Registration const& registration)
    : m_registration(registration)
{
}

void PushSubscription::visit_edges(JS::Cell::Visitor& visitor)
{
    Base::visit_edges(visitor);
    visitor.visit(m_options);
    visitor.visit(m_public_key_buffer);
    visitor.visit(m_auth_secret_buffer);
}

// https://w3c.github.io/push-api/#dom-pushsubscription-getkey
GC::Ptr<JS::ArrayBuffer> PushSubscription::get_key(Bindings::PushEncryptionKeyName name) const
{
    switch (name) {
    case Bindings::PushEncryptionKeyName::P256dh:
        return m_public_key_buffer;
    case Bindings::PushEncryptionKeyName::Auth:
        return m_auth_secret_buffer;
    }
    VERIFY_NOT_REACHED();
}

// https://w3c.github.io/push-api/#dom-pushsubscription-unsubscribe
GC::Ref<WebIDL::Promise> PushSubscription::unsubscribe()
{
    auto& realm = HTML::current_settings_object().realm();
    auto promise = WebIDL::create_promise(realm);
    PushManager::request(realm, *m_registration, Page::PushSubscriptionAction::Unsubscribe, {}, promise);
    return promise;
}

// https://w3c.github.io/push-api/#dom-pushsubscription-tojson
JS::ThrowCompletionOr<GC::Ref<JS::Object>> PushSubscription::to_json() const
{
    auto& realm = HTML::current_settings_object().realm();
    auto& vm = realm.vm();
    auto base64url = [&](ReadonlyBytes bytes) {
        return JS::PrimitiveString::create(vm, Utf16String::from_utf8(MUST(encode_base64url(bytes, AK::OmitPadding::Yes))));
    };
    auto keys = JS::Object::create(realm, realm.intrinsics().object_prototype());
    TRY(keys->create_data_property_or_throw(JS::PropertyKey { "p256dh"_utf16_fly_string }, base64url(m_public_key)));
    TRY(keys->create_data_property_or_throw(JS::PropertyKey { "auth"_utf16_fly_string }, base64url(m_auth_secret)));
    auto json = JS::Object::create(realm, realm.intrinsics().object_prototype());
    TRY(json->create_data_property_or_throw(JS::PropertyKey { "endpoint"_utf16_fly_string }, JS::PrimitiveString::create(vm, Utf16String::from_utf8(endpoint()))));
    TRY(json->create_data_property_or_throw(JS::PropertyKey { "expirationTime"_utf16_fly_string }, JS::js_null()));
    TRY(json->create_data_property_or_throw(JS::PropertyKey { "keys"_utf16_fly_string }, keys));
    return json;
}

}
