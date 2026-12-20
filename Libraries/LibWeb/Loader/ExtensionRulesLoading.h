/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibHTTP/HeaderList.h>
#include <LibWeb/Extensions/NetRequestIndex.h>
#include <LibWeb/Loader/LoadRequest.h>

// How a request that ResourceLoader makes meets the declarativeNetRequest rules of extensions.
namespace Web {

struct ExtensionRulesVerdict {
    NonnullRefPtr<Extensions::NetRequest::Matcher> matcher;
    Extensions::NetRequest::RequestDetails details;
    Extensions::NetRequest::Outcome outcome;

    bool looks_at_response() const { return !outcome.response_headers.is_empty() || matcher->has_response_header_rules(); }
};

// The verdict on a request to an HTTP(S) URL, unless no extension has rules or the request is one of an extension.
Optional<ExtensionRulesVerdict> evaluate_extension_rules(LoadRequest const&);

void report_extension_rule_matches(LoadRequest const&, Vector<Extensions::NetRequest::MatchedRule> const&);

NonnullRefPtr<HTTP::HeaderList> apply_header_operations(HTTP::HeaderList const&, ReadonlySpan<Extensions::NetRequest::HeaderOperation>, bool request);

// The headers of a redirect that the browser makes up for an extension; a CORS request may follow it, as in Chrome.
NonnullRefPtr<HTTP::HeaderList> extension_redirect_headers(LoadRequest const&, URL::URL const& location);


}
