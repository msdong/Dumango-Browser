/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/HashMap.h>
#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/JsonValue.h>
#include <LibGC/Heap.h>
#include <LibJS/Runtime/Error.h>
#include <LibJS/Runtime/JSONObject.h>
#include <LibJS/Runtime/NativeFunction.h>
#include <LibJS/Runtime/PrimitiveString.h>
#include <LibJS/Runtime/Realm.h>
#include <LibJS/Script.h>
#include <LibURL/Origin.h>
#include <LibURL/URL.h>
#include <LibWeb/Bindings/MainThreadVM.h>
#include <LibWeb/Bindings/Wrappable.h>
#include <LibWeb/ContentSecurityPolicy/Policy.h>
#include <LibWeb/DOM/Document.h>
#include <LibWeb/Extensions/ExtensionAPI.h>
#include <LibWeb/Extensions/ImportScripts.h>
#include <LibWebCommon/Extensions/MatchPattern.h>
#include <LibWeb/HTML/LocalNavigable.h>
#include <LibWeb/HTML/PolicyContainers.h>
#include <LibWeb/HTML/Scripting/ExceptionReporter.h>
#include <LibWeb/HTML/Scripting/TemporaryExecutionContext.h>
#include <LibWeb/HTML/Window.h>
#include <LibWeb/Page/Page.h>
#include <LibWeb/WebIDL/Promise.h>

namespace Web::Extensions {

// The API an extension's scripts see as chrome and browser, built on one function that asks the browser and one that
// it calls with events. In a content script it runs first in the extension's world, which the page's scripts cannot
// reach; in the extension's own pages it runs before their scripts. Its source is ExtensionAPI.js.
extern String const& extension_api_source;

// The hosts an extension may reach without CORS, by its id, as its own pages tell it.
static HashMap<String, Vector<String>>& host_permissions()
{
    static HashMap<String, Vector<String>> permissions;
    return permissions;
}

bool install_extension_api(JS::Realm& realm, HTML::Window& window, DOM::Document& document, String const& extension_id, String const& context_json)
{
    auto& vm = realm.vm();

    // The bridge to the browser: a method and its argument as JSON, answered with a promise of JSON.
    auto& global = Bindings::platform_object_for_window(window, realm);
    auto bridge = JS::NativeFunction::create(
        realm, GC::create_function(GC::Heap::the(), GC::captures(GC::Ref { realm }, GC::Ref { document }, extension_id), [](auto& realm_ref, auto& document, auto& extension_id, JS::VM& vm) -> JS::ThrowCompletionOr<JS::Value> {
            JS::Realm& realm = *realm_ref;
            auto method = TRY(vm.argument(0).to_utf16_string(vm)).to_utf8();
            auto payload = TRY(vm.argument(1).to_utf16_string(vm)).to_utf8();
            auto promise = WebIDL::create_promise(realm);
            auto navigable = document->navigable();
            if (!document->browsing_context() || !navigable) {
                WebIDL::reject_promise(realm, promise, JS::Value { JS::Error::create(realm, "Die Seite ist nicht mehr da"_utf16) });
                return promise->promise();
            }
            document->page().request_extension_call(navigable->id(), extension_id, method, payload, GC::create_function(GC::Heap::the(), GC::captures(realm_ref, promise), [](auto& callback_realm, auto& callback_promise, Optional<String> result, String error) {
                JS::Realm& realm = *callback_realm;
                HTML::TemporaryExecutionContext context { realm, HTML::TemporaryExecutionContext::CallbacksEnabled::Yes };
                auto& vm = realm.vm();
                if (!error.is_empty()) {
                    WebIDL::reject_promise(realm, callback_promise, JS::Value { JS::Error::create(realm, Utf16String::from_utf8(error)) });
                    return;
                }
                auto value = result.has_value() ? JS::Value { JS::PrimitiveString::create(vm, Utf16String::from_utf8(*result)) } : JS::js_undefined();
                WebIDL::resolve_promise(realm, callback_promise, value);
            }));
            return promise->promise();
        }),
        2, "__dumangoExtensionBridge"_utf16_fly_string, &realm);
    global.define_direct_property("__dumangoExtensionBridge"_utf16_fly_string, bridge, JS::Attribute::Configurable | JS::Attribute::Writable);

    HTML::TemporaryExecutionContext context { realm, HTML::TemporaryExecutionContext::CallbacksEnabled::Yes };
    auto script = JS::Script::parse(Utf16String::from_utf8(extension_api_source), realm, "dumango-extension-api"sv);
    if (script.is_error())
        return false;
    auto factory = vm.run(script.value());
    if (factory.is_error() || !factory.value().is_function())
        return false;
    auto context_text = Utf16String::from_utf8(context_json);
    auto context_object = JS::JSONObject::parse_json(vm, context_text.utf16_view());
    if (context_object.is_error())
        return false;
    auto applied = JS::call(vm, factory.value(), JS::js_undefined(), context_object.value());
    if (applied.is_error()) {
        HTML::report_exception(applied.release_error(), realm);
        return false;
    }
    return true;
}

void install_extension_page_api(DOM::Document& document)
{
    auto const& url = document.url();
    if (url.scheme() != "dumango-extension"sv || !document.browsing_context() || !document.window())
        return;
    if (document.origin().is_opaque() || !url.origin().is_same_origin(document.origin()))
        return;
    auto extension_id = MUST(String::from_utf8(url.serialized_host()));
    if (document.extension_realm(extension_id))
        return;

    // NB: The browser answers only for an enabled extension, and only to the process it gave the extension's pages.
    auto context_json = document.page().client().page_did_request_extension_page_context(url);
    if (!context_json.has_value())
        return;
    auto context = JsonValue::from_string(*context_json);
    if (context.is_error() || !context.value().is_object())
        return;
    auto const& object = context.value().as_object();

    // https://developer.chrome.com/docs/extensions/reference/manifest/content-security-policy
    if (auto policy_text = object.get_string("contentSecurityPolicy"sv); policy_text.has_value()) {
        auto policy = ContentSecurityPolicy::Policy::parse_a_serialized_csp(*policy_text, ContentSecurityPolicy::Policy::Source::Header, ContentSecurityPolicy::Policy::Disposition::Enforce);
        policy->set_self_origin(document.origin());
        document.policy_container()->csp_list.enforce_policy(policy);
    }

    Vector<String> hosts;
    if (auto array = object.get_array("hostPermissions"sv); array.has_value()) {
        array->for_each([&](JsonValue const& value) {
            if (value.is_string())
                hosts.append(value.as_string());
        });
    }
    host_permissions().set(extension_id, move(hosts));

    auto& realm = document.window()->principal_realm();
    document.set_extension_realm(extension_id, realm);
    // NB: Chrome runs a background service worker in a worker; here it runs in the background page, which gives it the
    //     worker's importScripts().
    if (object.get_bool("isBackground"sv).value_or(false) && object.get_bool("isServiceWorker"sv).value_or(false))
        install_import_scripts(realm, *document.window(), document, extension_id);
    install_extension_api(realm, *document.window(), document, extension_id, *context_json);
}

bool extension_may_fetch_without_cors(URL::Origin const& origin, URL::URL const& url)
{
    if (origin.is_opaque() || origin.scheme() != "dumango-extension"sv)
        return false;
    if (!url.scheme().is_one_of("http"sv, "https"sv, "ws"sv, "wss"sv))
        return false;
    auto hosts = host_permissions().get(origin.host().serialize());
    if (!hosts.has_value())
        return false;
    return any_of(*hosts, [&](auto const& pattern) { return match_pattern_matches(pattern, url); });
}

u32 dispatch_extension_event_to_realm(JS::Realm& realm, HTML::Window& window, String const& name, String const& payload_json)
{
    auto& vm = realm.vm();
    HTML::TemporaryExecutionContext context { realm, HTML::TemporaryExecutionContext::CallbacksEnabled::Yes };
    auto& global = Bindings::platform_object_for_window(window, realm);
    auto handler = global.get(JS::PropertyKey { "__dumangoExtensionEvent"_utf16_fly_string });
    if (handler.is_error() || !handler.value().is_function())
        return 0;
    auto result = JS::call(vm, handler.value(), JS::js_undefined(), JS::Value { JS::PrimitiveString::create(vm, Utf16String::from_utf8(name)) }, JS::Value { JS::PrimitiveString::create(vm, Utf16String::from_utf8(payload_json)) });
    if (result.is_error()) {
        HTML::report_exception(result.release_error(), realm);
        return 0;
    }
    if (!result.value().is_number())
        return 0;
    return static_cast<u32>(max(0.0, result.value().as_double()));
}

}
