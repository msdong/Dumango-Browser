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
#include <LibWeb/Extensions/ExtensionAPI.h>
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

static GC::Ptr<JS::Realm> create_isolated_world(DOM::Document& document, String const& world_id)
{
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
    document.set_extension_realm(world_id, realm);
    return realm;
}

static GC::Ptr<JS::Realm> realm_for_extension(DOM::Document& document, ContentScriptBatch const& batch)
{
    if (auto realm = document.extension_realm(batch.extension_id))
        return realm;
    auto realm = create_isolated_world(document, batch.extension_id);
    if (!realm || !document.window())
        return nullptr;
    if (!install_extension_api(*realm, *document.window(), document, batch.extension_id, batch.context_json))
        return nullptr;
    return realm;
}

GC::Ptr<JS::Realm> browser_world_realm(DOM::Document& document, String const& world_id)
{
    if (auto realm = document.extension_realm(world_id))
        return realm;
    return create_isolated_world(document, world_id);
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
        GC::Ptr<JS::Realm> realm;
        if (batch.main_world)
            realm = document.window() ? &document.window()->principal_realm() : nullptr;
        else
            realm = realm_for_extension(document, batch);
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

u32 dispatch_extension_event(DOM::Document& document, String const& extension_id, String const& name, String const& payload_json)
{
    auto realm = document.extension_realm(extension_id);
    if (!realm || !document.window())
        return 0;
    return dispatch_extension_event_to_realm(*realm, *document.window(), name, payload_json);
}

Optional<String> run_extension_scripts(DOM::Document& document, String const& extension_id, String const& context_json, Vector<String> const& sources, bool main_world)
{
    if (!document.browsing_context() || !document.window())
        return {};
    auto const& url = document.url();
    if (!url.scheme().is_one_of("http"sv, "https"sv, "file"sv))
        return {};
    ContentScriptBatch batch { .extension_id = extension_id, .run_at = RunAt::DocumentIdle, .main_world = main_world, .js = {}, .css = {}, .context_json = context_json };
    // NB: The page's own world gets no extension API, as in Chrome.
    auto realm = main_world ? GC::Ptr<JS::Realm> { &document.window()->principal_realm() } : realm_for_extension(document, batch);
    if (!realm)
        return {};
    auto& vm = realm->vm();
    HTML::TemporaryExecutionContext context { *realm, HTML::TemporaryExecutionContext::CallbacksEnabled::Yes };
    JS::Value last_value = JS::js_undefined();
    for (size_t index = 0; index < sources.size(); ++index) {
        auto script = JS::Script::parse(Utf16String::from_utf8(sources[index]), *realm, MUST(String::formatted("dumango-extension://{}/injected-script-{}.js", extension_id, index)));
        if (script.is_error())
            return {};
        auto result = vm.run(script.value());
        if (result.is_error()) {
            HTML::report_exception(result.release_error(), *realm);
            return {};
        }
        last_value = result.value();
    }
    // NB: The result goes back as JSON, as Chrome's structured clone of it would; what JSON cannot hold is null.
    auto json = JS::JSONObject::stringify_impl(vm, last_value, JS::js_undefined(), JS::js_undefined());
    if (json.is_error() || !json.value().has_value())
        return "null"_string;
    return json.value()->to_utf8();
}

void insert_extension_style_sheet(DOM::Document& document, String const& css)
{
    auto const& url = document.url();
    if (!document.browsing_context() || !url.scheme().is_one_of("http"sv, "https"sv, "file"sv))
        return;
    document.add_extension_style_sheet(css);
}

}
