/*
 * Copyright (c) 2022, Luke Wilde <lukew@serenityos.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Utf8View.h>
#include <LibCore/EventLoop.h>
#include <LibWeb/Bindings/MainThreadVM.h>
#include <LibWeb/CSS/Parser/Parser.h>
#include <LibWeb/CSS/StyleSheetState.h>
#include <LibWeb/Platform/EventLoopPlugin.h>

// NB: Not in a global's constructor: in a static fuzzer, LibJS's error types may not be constructed yet by then.
extern "C" int LLVMFuzzerInitialize(int*, char***)
{
    // Parts of LibWeb defer work to the event loop, which must exist even though it never runs.
    static Core::EventLoop event_loop;
    Web::Platform::EventLoopPlugin::install(*new Web::Platform::EventLoopPlugin);
    Web::Bindings::initialize_agent(Web::HTML::AgentType::SimilarOriginWindow);
    return 0;
}

extern "C" int LLVMFuzzerTestOneInput(uint8_t const* data, size_t size)
{
    AK::set_debug_enabled(false);

    // NB: Style sheets reach the parser decoded, as valid text: invalid UTF-8 would only trip this entry point's check.
    StringView css { data, size };
    if (!Utf8View { css }.validate())
        return 0;
    (void)Web::parse_css_stylesheet(Web::CSS::Parser::ParsingParams {}, css);
    return 0;
}
