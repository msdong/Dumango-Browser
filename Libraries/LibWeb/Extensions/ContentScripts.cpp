/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Atomic.h>
#include <LibGC/Heap.h>
#include <LibJS/Runtime/JSONObject.h>
#include <LibJS/Runtime/NativeFunction.h>
#include <LibJS/Runtime/PrimitiveString.h>
#include <LibJS/Runtime/Realm.h>
#include <LibJS/Script.h>
#include <LibWeb/Bindings/HostDefined.h>
#include <LibWeb/Bindings/Intrinsics.h>
#include <LibWeb/Bindings/MainThreadVM.h>
#include <LibWeb/Bindings/PrincipalHostDefined.h>
#include <LibWeb/Bindings/Wrappable.h>
#include <LibWeb/Bindings/WrapperWorld.h>
#include <LibWeb/DOM/Document.h>
#include <LibWeb/Extensions/ContentScripts.h>
#include <LibWeb/HTML/BrowsingContext.h>
#include <LibWeb/HTML/LocalNavigable.h>
#include <LibWeb/HTML/Navigable.h>
#include <LibWeb/HTML/Scripting/ExceptionReporter.h>
#include <LibWeb/HTML/Scripting/TemporaryExecutionContext.h>
#include <LibWeb/HTML/Window.h>
#include <LibWeb/HTML/WindowProxy.h>
#include <LibWeb/Page/Page.h>
#include <LibWeb/WebIDL/Promise.h>

namespace Web::Extensions {

static Atomic<bool> s_content_scripts_active { false };

void set_content_scripts_active(bool active)
{
    s_content_scripts_active = active;
}

bool content_scripts_active()
{
    return s_content_scripts_active;
}

// The API an extension's scripts see as chrome and browser, built on one function that asks the browser and one that
// it calls with events. It runs first in the extension's world, which the page's scripts cannot reach.
static constexpr auto api_bootstrap = R"~~~(
(context => {
    "use strict";
    const bridge = globalThis.__dumangoExtensionBridge;
    delete globalThis.__dumangoExtensionBridge;
    const id = context.id;
    const listeners = { message: [], storage: [] };
    const call = (method, argument) => bridge(method, JSON.stringify(argument ?? null)).then(text => (text ? JSON.parse(text) : undefined));
    const withCallback = (promise, callback) => {
        if (typeof callback !== "function") return promise;
        promise.then(value => callback(value), error => {
            api.runtime.lastError = { message: String(error && error.message || error) };
            try { callback(); } finally { api.runtime.lastError = undefined; }
        });
        return undefined;
    };
    const event = list => ({
        addListener: listener => { if (!list.includes(listener)) list.push(listener); },
        removeListener: listener => { const index = list.indexOf(listener); if (index >= 0) list.splice(index, 1); },
        hasListener: listener => list.includes(listener),
        hasListeners: () => list.length > 0,
    });
    const storageArea = area => ({
        get: (keys, callback) => withCallback(call("storage.get", { area, keys: typeof keys === "function" ? null : keys ?? null }), typeof keys === "function" ? keys : callback),
        set: (items, callback) => withCallback(call("storage.set", { area, items }), callback),
        remove: (keys, callback) => withCallback(call("storage.remove", { area, keys }), callback),
        clear: callback => withCallback(call("storage.clear", { area }), callback),
        getBytesInUse: (keys, callback) => withCallback(Promise.resolve(0), typeof keys === "function" ? keys : callback),
    });
    const getMessage = (name, substitutions) => {
        const entry = context.messages && Object.entries(context.messages).find(([key]) => key.toLowerCase() === String(name).toLowerCase());
        if (!entry) return "";
        let message = entry[1].message ?? "";
        const values = Array.isArray(substitutions) ? substitutions : substitutions === undefined ? [] : [substitutions];
        message = message.replace(/\$([a-z0-9_@]+)\$/gi, (whole, placeholder) => {
            const content = entry[1].placeholders && entry[1].placeholders[placeholder.toLowerCase()]?.content;
            return content ?? whole;
        });
        return message.replace(/\$(\d)/g, (whole, digit) => values[Number(digit) - 1] ?? "");
    };
    const api = {
        runtime: {
            id,
            lastError: undefined,
            getURL: path => `dumango-extension://${id}/${String(path).replace(/^\//, "")}`,
            getManifest: () => JSON.parse(JSON.stringify(context.manifest ?? {})),
            sendMessage: (...args) => {
                const callback = typeof args[args.length - 1] === "function" ? args.pop() : undefined;
                const message = args.length >= 2 && typeof args[0] === "string" ? args[1] : args[0];
                return withCallback(call("runtime.sendMessage", { message }), callback);
            },
            onMessage: event(listeners.message),
            connect: () => { throw new Error("runtime.connect wird noch nicht unterstützt"); },
        },
        storage: {
            local: storageArea("local"),
            sync: storageArea("sync"),
            session: storageArea("session"),
            onChanged: event(listeners.storage),
        },
        i18n: {
            getMessage,
            getUILanguage: () => "de",
            detectLanguage: (text, callback) => withCallback(Promise.resolve({ isReliable: false, languages: [] }), callback),
        },
    };
    api.extension = { getURL: api.runtime.getURL, inIncognitoContext: false };
    Object.defineProperty(globalThis, "__dumangoExtensionEvent", {
        value: (name, payload) => {
            const data = JSON.parse(payload);
            if (name === "storage.changed") {
                for (const listener of [...listeners.storage]) listener(data.changes, data.area);
                return;
            }
            if (name === "runtime.message") {
                let answered = false;
                const sendResponse = response => {
                    if (answered) return;
                    answered = true;
                    call("runtime.reply", { replyId: data.replyId, response });
                };
                let keepOpen = false;
                for (const listener of [...listeners.message]) {
                    const result = listener(data.message, data.sender ?? { id }, sendResponse);
                    if (result === true) keepOpen = true;
                    else if (result && typeof result.then === "function") {
                        keepOpen = true;
                        result.then(sendResponse, () => sendResponse(undefined));
                    }
                }
                if (!keepOpen) sendResponse(undefined);
            }
        },
    });
    globalThis.chrome = api;
    globalThis.browser = api;
})
)~~~"sv;

static GC::Ptr<JS::Realm> realm_for_extension(DOM::Document& document, ContentScriptBatch const& batch)
{
    if (auto realm = document.extension_realm(batch.extension_id))
        return realm;
    auto window = document.window();
    auto browsing_context = document.browsing_context();
    if (!window || !browsing_context)
        return nullptr;

    // NB: The world of an extension shares the page's document and window, as objects, but none of the page's
    //     JavaScript: Neither sees what the other defines.
    auto& vm = Bindings::main_thread_vm();
    auto world = vm.heap().allocate<Bindings::WrapperWorld>(Bindings::WrapperWorld::Type::Extension);
    auto execution_context = Bindings::create_a_new_javascript_realm(
        vm,
        HTML::CrossOriginIsolationMode::None,
        [&](JS::Realm& realm) -> GC::Ref<JS::Object> {
            return Bindings::create_global_object_wrapper(realm, GC::Ref { *window });
        },
        [&](JS::Realm& realm) -> GC::Ref<JS::Object> {
            return browsing_context->window_proxy_for(*world, realm)->object();
        });
    auto& realm = *execution_context->realm();
    auto intrinsics = realm.create<Bindings::Intrinsics>(realm);
    realm.set_host_defined(realm.heap().allocate<Bindings::HostDefined>(intrinsics, *world, window->principal_realm()));
    Bindings::cache_global_object_wrapper(realm);
    if (Bindings::initialize_window_web_interfaces(*window, realm).is_error())
        return nullptr;
    document.set_extension_realm(batch.extension_id, realm);

    // The bridge to the browser: a method and its argument as JSON, answered with a promise of JSON.
    auto& global = Bindings::platform_object_for_window(*window, realm);
    auto bridge = JS::NativeFunction::create(
        realm, GC::create_function(GC::Heap::the(), GC::captures(GC::Ref { realm }, GC::Ref { document }, batch.extension_id), [](auto& realm_ref, auto& document, auto& extension_id, JS::VM& vm) -> JS::ThrowCompletionOr<JS::Value> {
            JS::Realm& realm = *realm_ref;
            auto method = TRY(vm.argument(0).to_utf16_string(vm)).to_utf8();
            auto payload = TRY(vm.argument(1).to_utf16_string(vm)).to_utf8();
            auto promise = WebIDL::create_promise(realm);
            if (!document->browsing_context()) {
                WebIDL::reject_promise(realm, promise, JS::Value { JS::PrimitiveString::create(vm, "Die Seite ist nicht mehr da"_utf16) });
                return promise->promise();
            }
            document->page().request_extension_call(extension_id, method, payload, GC::create_function(GC::Heap::the(), GC::captures(realm_ref, promise), [](auto& callback_realm, auto& callback_promise, Optional<String> result, String error) {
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
    auto script = JS::Script::parse(Utf16String::from_utf8(api_bootstrap), realm, "dumango-extension-api"sv);
    if (script.is_error()) {
        return nullptr;
    }
    auto factory = vm.run(script.value());
    if (factory.is_error() || !factory.value().is_function()) {
        return nullptr;
    }
    auto context_text = Utf16String::from_utf8(batch.context_json);
    auto context_object = JS::JSONObject::parse_json(vm, context_text.utf16_view());
    if (context_object.is_error())
        return nullptr;
    auto applied = JS::call(vm, factory.value(), JS::js_undefined(), context_object.value());
    if (applied.is_error()) {
        HTML::report_exception(applied.release_error(), realm);
        return nullptr;
    }
    return realm;
}

static String file_name_for(ContentScriptBatch const& batch, size_t index)
{
    return MUST(String::formatted("dumango-extension://{}/content-script-{}.js", batch.extension_id, index));
}

void prepare_content_scripts(DOM::Document& document, bool is_top_level)
{
    if (!content_scripts_active() || !document.browsing_context() || document.extension_content_scripts().has_value())
        return;
    auto const& url = document.url();
    if (!url.scheme().is_one_of("http"sv, "https"sv, "file"sv))
        return;
    document.set_extension_content_scripts(document.page().client().page_did_request_content_scripts(url, is_top_level));
}

void run_content_scripts(DOM::Document& document, RunAt run_at)
{
    if (!content_scripts_active() || !document.browsing_context())
        return;
    auto const& url = document.url();
    if (!url.scheme().is_one_of("http"sv, "https"sv, "file"sv))
        return;

    // NB: The scripts are asked for once, as the document is created, and kept for the points of its load.
    if (!document.extension_content_scripts().has_value())
        return;
    auto const& batches = *document.extension_content_scripts();
    for (auto const& batch : batches) {
        if (batch.run_at != run_at)
            continue;
        if (!batch.css.is_empty())
            document.add_extension_style_sheet(batch.css);
        if (batch.js.is_empty())
            continue;
        auto realm = realm_for_extension(document, batch);
        if (!realm)
            continue;
        auto& vm = realm->vm();
        for (size_t index = 0; index < batch.js.size(); ++index) {
            HTML::TemporaryExecutionContext context { *realm, HTML::TemporaryExecutionContext::CallbacksEnabled::Yes };
            auto script = JS::Script::parse(Utf16String::from_utf8(batch.js[index]), *realm, file_name_for(batch, index));
            if (script.is_error()) {
                dbgln("Extension {}: content script {} does not parse", batch.extension_id, index);
                continue;
            }
            if (auto result = vm.run(script.value()); result.is_error())
                HTML::report_exception(result.release_error(), *realm);
        }
    }
}

void dispatch_extension_event(DOM::Document& document, String const& extension_id, String const& name, String const& payload_json)
{
    auto realm = document.extension_realm(extension_id);
    if (!realm || !document.window())
        return;
    auto& vm = realm->vm();
    HTML::TemporaryExecutionContext context { *realm, HTML::TemporaryExecutionContext::CallbacksEnabled::Yes };
    auto& global = Bindings::platform_object_for_window(*document.window(), *realm);
    auto handler = global.get(JS::PropertyKey { "__dumangoExtensionEvent"_utf16_fly_string });
    if (handler.is_error() || !handler.value().is_function())
        return;
    auto result = JS::call(vm, handler.value(), JS::js_undefined(), JS::Value { JS::PrimitiveString::create(vm, Utf16String::from_utf8(name)) }, JS::Value { JS::PrimitiveString::create(vm, Utf16String::from_utf8(payload_json)) });
    if (result.is_error())
        HTML::report_exception(result.release_error(), *realm);
}

}
