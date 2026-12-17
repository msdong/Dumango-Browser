/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Utf16String.h>
#include <AK/Utf8View.h>
#include <LibCore/EventLoop.h>
#include <LibGC/Root.h>
#include <LibWeb/Bindings/MainThreadVM.h>
#include <LibWeb/Bindings/PrincipalHostDefined.h>
#include <LibWeb/DOM/DocumentFragment.h>
#include <LibWeb/DOM/Element.h>
#include <LibWeb/HTML/HTMLDocument.h>
#include <LibWeb/HTML/Parser/HTMLParser.h>
#include <LibWeb/HTML/Window.h>
#include <LibWeb/Platform/EventLoopPlugin.h>
#include <LibWeb/Platform/FontPlugin.h>

// Tree construction (the adoption agency, foster parenting, templates, foreign content, declarative shadow roots) is
// where the engines' parser use-after-free bugs come from. Markup is parsed as a fragment in a context element that
// the first byte picks, so that every insertion mode can be reached, then serialized again. The context stays out of
// the document, as with createContextualFragment() on a detached range, so that nothing in the markup is fetched.

static GC::Root<Web::HTML::HTMLDocument> s_document;

extern "C" int LLVMFuzzerInitialize(int*, char***)
{
    // Media elements and other parts of LibWeb defer work to the event loop, which must exist even though it never runs.
    static Core::EventLoop event_loop;
    Web::Platform::EventLoopPlugin::install(*new Web::Platform::EventLoopPlugin);
    Web::Platform::FontPlugin::install(*new Web::Platform::FontPlugin { false });
    Web::Bindings::initialize_agent(Web::HTML::AgentType::SimilarOriginWindow);

    auto realm = Web::Bindings::create_a_principal_javascript_realm();
    auto* window = Web::HTML::window_from_global_object(realm->global_object());
    VERIFY(window);
    auto document = Web::HTML::HTMLDocument::create(Web::Bindings::principal_host_defined_page(*realm), *window);
    document->set_document_type(Web::DOM::Document::Type::HTML);
    document->set_window(*window);
    window->set_associated_document(document);
    auto root = MUST(document->create_element("html"_utf16, Web::Bindings::ElementCreationOptions {}));
    MUST(document->append_child(root));
    s_document = GC::make_root(*document);
    return 0;
}

extern "C" int LLVMFuzzerTestOneInput(uint8_t const* data, size_t size)
{
    AK::set_debug_enabled(false);
    if (size < 1)
        return 0;

    static constexpr Array context_names { "body"sv, "div"sv, "table"sv, "tr"sv, "select"sv, "template"sv, "textarea"sv, "svg"sv, "math"sv, "html"sv };
    auto selector = data[0];
    StringView markup { data + 1, size - 1 };
    if (!Utf8View { markup }.validate())
        return 0;

    Web::DOM::Document& document = *s_document;
    auto context = MUST(document.create_element(Utf16String::from_utf8(context_names[selector % context_names.size()]), Web::Bindings::ElementCreationOptions {}));

    auto text = Utf16String::from_utf8_without_validation(markup);
    auto shadow_roots = (selector & 0x10) ? Web::HTML::HTMLParser::AllowDeclarativeShadowRoots::Yes : Web::HTML::HTMLParser::AllowDeclarativeShadowRoots::No;
    auto fast_path = (selector & 0x20) ? Web::HTML::FragmentFastPath::Skip : Web::HTML::FragmentFastPath::Allow;
    auto scripting = (selector & 0x40) ? Web::HTML::ParserScriptingMode::Fragment : Web::HTML::ParserScriptingMode::Inert;
    auto fragment = Web::HTML::HTMLParser::parse_html_fragment(context, text.utf16_view(), shadow_roots, scripting, fast_path);
    if (!fragment.is_error()) {
        MUST(context->append_child(fragment.release_value()));
        (void)Web::HTML::HTMLParser::serialize_html_fragment(*context, Web::HTML::HTMLParser::SerializableShadowRoots::Yes, {});
    }

    return 0;
}
