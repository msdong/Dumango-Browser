/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/String.h>
#include <AK/Vector.h>
#include <LibHTTP/Header.h>
#include <LibJS/Forward.h>
#include <LibURL/Forward.h>
#include <LibWeb/Export.h>
#include <LibWeb/Forward.h>

namespace Web::Extensions {

// A file of an extension at dumango-extension://<id>/<path>, which the browser reads for the process.
struct ExtensionFile {
    ByteBuffer body;
    Vector<HTTP::Header> headers;
};

// Gives a realm the chrome and browser objects of an extension, which speak for it through the document's page.
WEB_API bool install_extension_api(JS::Realm&, HTML::Window&, DOM::Document&, String const& extension_id, String const& context_json);

// Gives a page of an extension, such as its background page or popup, the extension's API in its own realm, before
// any of its scripts run, and the extension's content security policy.
WEB_API void install_extension_page_api(DOM::Document&);

// Whether a page of an extension may fetch a URL without CORS, as one with permission for its host may.
WEB_API bool extension_may_fetch_without_cors(URL::Origin const&, URL::URL const&);

// Hands an event of the browser to the API in a realm, and answers how many of its listeners will reply to it.
WEB_API u32 dispatch_extension_event_to_realm(JS::Realm&, HTML::Window&, String const& name, String const& payload_json);

}
