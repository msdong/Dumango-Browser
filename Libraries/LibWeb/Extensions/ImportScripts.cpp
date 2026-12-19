/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibGC/Heap.h>
#include <LibJS/ParserError.h>
#include <LibJS/Runtime/Error.h>
#include <LibJS/Runtime/NativeFunction.h>
#include <LibJS/Runtime/Realm.h>
#include <LibJS/Script.h>
#include <LibURL/URL.h>
#include <LibWeb/Bindings/Wrappable.h>
#include <LibWeb/DOM/Document.h>
#include <LibWeb/Extensions/ExtensionAPI.h>
#include <LibWeb/Extensions/ImportScripts.h>
#include <LibWeb/HTML/Window.h>
#include <LibWeb/Page/Page.h>

namespace Web::Extensions {

void install_import_scripts(JS::Realm& realm, HTML::Window& window, DOM::Document& document, String const& extension_id)
{
    auto& global = Bindings::platform_object_for_window(window, realm);
    auto import_scripts = JS::NativeFunction::create(
        realm, GC::create_function(GC::Heap::the(), GC::captures(GC::Ref { realm }, GC::Ref { document }, extension_id), [](auto& realm_ref, auto& document, auto& extension_id, JS::VM& vm) -> JS::ThrowCompletionOr<JS::Value> {
            JS::Realm& realm = *realm_ref;
            // NB: As in a worker, every URL is checked before any script runs.
            Vector<URL::URL> urls;
            for (size_t i = 0; i < vm.argument_count(); ++i) {
                auto text = TRY(vm.argument(i).to_utf16_string(vm));
                auto url = document->encoding_parse_url(text.utf16_view());
                if (!url.has_value())
                    return vm.throw_completion<JS::SyntaxError>(Utf16String::formatted("importScripts: ungültige Adresse {}", text));
                if (url->scheme() != "dumango-extension"sv || url->serialized_host() != extension_id.bytes_as_string_view())
                    return vm.throw_completion<JS::TypeError>(Utf16String::formatted("importScripts: nur Dateien der Erweiterung, nicht {}", text));
                urls.append(url.release_value());
            }
            for (auto const& url : urls) {
                if (!document->browsing_context())
                    return vm.throw_completion<JS::Error>("importScripts: Die Seite ist nicht mehr da"_utf16);
                auto file = document->page().client().page_did_request_extension_file(url);
                if (!file.has_value())
                    return vm.throw_completion<JS::Error>(Utf16String::formatted("importScripts: {} kann nicht geladen werden", url.serialize()));
                auto source = String::from_utf8(StringView { file->body.bytes() });
                if (source.is_error())
                    return vm.throw_completion<JS::SyntaxError>(Utf16String::formatted("importScripts: {} ist kein UTF-8", url.serialize()));
                auto filename = url.serialize().to_byte_string();
                auto script = JS::Script::parse(Utf16String::from_utf8(source.value()), realm, filename);
                if (script.is_error())
                    return vm.throw_completion<JS::SyntaxError>(script.error().first().to_utf16_string());
                if (auto completion = vm.run(script.value()); completion.is_error())
                    return completion.release_error();
            }
            return JS::js_undefined();
        }),
        0, "importScripts"_utf16_fly_string, &realm);
    global.define_direct_property("importScripts"_utf16_fly_string, import_scripts, JS::Attribute::Configurable | JS::Attribute::Writable);
}

}
