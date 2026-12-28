/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/AtomicRefCounted.h>
#include <AK/ByteBuffer.h>
#include <AK/NonnullOwnPtr.h>
#include <AK/Span.h>
#include <LibCore/ImmutableSharedBuffer.h>
#include <AK/Mutex.h>
#include <LibURL/URL.h>
#include <LibWeb/Export.h>
#include <LibWebCommon/Extensions/NetRequestCompile.h>

namespace regex {
class ECMAScriptRegex;
}

namespace HTTP {
class HeaderList;
}

// The rules of all extensions, in a form that the processes showing web pages share as it is, without reading it into
// a copy of their own: one table of the rules and one of the words of their URL filters, which a request looks up its
// own words in, as Chrome's url_pattern_index does.
namespace Web::Extensions::NetRequest {

namespace Format {
struct Context;
}

struct WEB_API RequestDetails {
    URL::URL url;
    // The origin of the document or worker that made the request, or of the one that started a navigation.
    Optional<URL::Origin> initiator;
    ResourceType type { ResourceType::Other };
    RequestMethod method { RequestMethod::Get };
    // The documents a request is made in, whose allowAllRequests rules apply to it too.
    Optional<URL::URL> top_level_document;
    Optional<URL::URL> frame_document;
};

struct WEB_API Outcome {
    enum class Kind : u8 {
        None,
        Block,
        Allow,
        Redirect,
    };
    Kind kind { Kind::None };
    // Where a redirect or an upgrade of the scheme sends the request, or the file of an extension it loads instead.
    Optional<URL::URL> redirect_url;
    bool redirect_is_extension_file { false };
    Vector<HeaderOperation> request_headers;
    Vector<HeaderOperation> response_headers;
    Vector<MatchedRule> matched;
    // What decided the request for each extension, which rules that look at its response headers must outrank.
    struct Decision {
        u16 extension { 0 };
        i32 priority { 0 };
        bool allows { false };
    };
    Vector<Decision> decisions;
};

class WEB_API Matcher final : public AtomicRefCounted<Matcher> {
public:
    static ErrorOr<NonnullRefPtr<Matcher>> create(Core::ImmutableSharedBuffer);
    ~Matcher();

    Outcome evaluate(RequestDetails const&) const;
    // Whether a rule that looks at the response's headers blocks the response, once they arrived.
    Optional<MatchedRule> block_by_response_headers(RequestDetails const&, Outcome const&, HTTP::HeaderList const&) const;
    bool has_response_header_rules() const;
    size_t rule_count() const;

    // The rules the processes showing web pages use now, which the browser replaces whenever extensions change theirs.
    static void set_current(RefPtr<Matcher>);
    static RefPtr<Matcher> current();

private:
    explicit Matcher(Core::ImmutableSharedBuffer);
    ErrorOr<void> validate();
    void for_each_candidate(Format::Context const&, Function<void(u32 rule)> const&) const;
    bool rule_matches(u32 rule, Format::Context const&) const;
    bool regex_matches(u32 regex_index, StringView url, bool case_sensitive) const;
    Optional<Vector<String>> regex_captures(u32 regex_index, StringView url) const;
    Optional<Format::Context> context_for(URL::URL const&, Optional<URL::Origin> const&, ResourceType, RequestMethod) const;

    Core::ImmutableSharedBuffer m_buffer;
    ReadonlyBytes m_bytes;
    Vector<OwnPtr<regex::ECMAScriptRegex>> m_regexes;
    mutable Mutex m_regex_mutex;
};

// Whether this process reports the rules that matched to the browser.
WEB_API void set_report_matches(bool);
WEB_API bool report_matches();

// The actions that only come into play once a rule matched.
WEB_API Optional<URL::URL> redirect_target(StringView action_json, URL::URL const& request_url, StringView extension_id, Optional<Vector<String>> const& regex_captures);
WEB_API Vector<HeaderOperation> header_operations(StringView action_json, bool request);
WEB_API bool response_headers_match(StringView condition_json, HTTP::HeaderList const&);

}
