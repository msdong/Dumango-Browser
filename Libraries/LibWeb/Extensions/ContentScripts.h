/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/String.h>
#include <AK/Vector.h>
#include <LibWeb/Export.h>
#include <LibWeb/Forward.h>

namespace Web::Extensions {

// https://developer.chrome.com/docs/extensions/reference/manifest/content-scripts#run_time
enum class RunAt : u8 {
    DocumentStart,
    DocumentEnd,
    DocumentIdle,
};

// The scripts and styles of one extension for one point of a document's load, as the UI process gives them, with what
// the extension's API needs to know about it: its manifest and messages, as JSON.
struct ContentScriptBatch {
    String extension_id;
    RunAt run_at { RunAt::DocumentIdle };
    Vector<String> js;
    String css;
    String context_json;
};

// Whether any enabled extension has content scripts, which the UI process tells every process; without one, no
// document asks for them.
WEB_API void set_content_scripts_active(bool);
WEB_API bool content_scripts_active();

// Asks the browser for the scripts of the extensions for a document as it is created.
WEB_API void prepare_content_scripts(DOM::Document&, bool is_top_level);
// Runs what the extensions have for the document at this point of its load, each in a world of its own.
// NB: document_start runs as the document becomes active, as its window is the page's only then.
WEB_API void run_content_scripts(DOM::Document&, RunAt);

// Hands an event of the browser, such as a message, to the content scripts of an extension in the document.
WEB_API void dispatch_extension_event(DOM::Document&, String const& extension_id, String const& name, String const& payload_json);

}
