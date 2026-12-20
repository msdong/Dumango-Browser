/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/JsonObject.h>
#include <AK/Optional.h>
#include <AK/String.h>
#include <AK/Vector.h>
#include <LibWebCommon/Export.h>

// https://developer.chrome.com/docs/extensions/reference/api/declarativeNetRequest
namespace Web::Extensions::NetRequest {

// The limits of Chrome, which extensions are written for.
static constexpr size_t maximum_static_rulesets = 100;
static constexpr size_t maximum_enabled_static_rulesets = 50;
static constexpr size_t guaranteed_minimum_static_rules = 30000;
static constexpr size_t maximum_dynamic_rules = 30000;
static constexpr size_t maximum_unsafe_dynamic_rules = 5000;
static constexpr size_t maximum_session_rules = 5000;
static constexpr size_t maximum_unsafe_session_rules = 5000;
static constexpr size_t maximum_regex_rules = 1000;
static constexpr size_t maximum_regex_length = 4096;
static constexpr auto dynamic_ruleset_id = "_dynamic"sv;
static constexpr auto session_ruleset_id = "_session"sv;

enum class ResourceType : u8 {
    MainFrame,
    SubFrame,
    Stylesheet,
    Script,
    Image,
    Font,
    Object,
    XMLHttpRequest,
    Ping,
    CSPReport,
    Media,
    WebSocket,
    WebTransport,
    WebBundle,
    Other,
};
static constexpr size_t resource_type_count = 15;
WEBCOMMON_API Optional<ResourceType> resource_type_from_string(StringView);
WEBCOMMON_API StringView resource_type_name(ResourceType);
constexpr u16 bit(ResourceType type) { return static_cast<u16>(1u << static_cast<u8>(type)); }

enum class RequestMethod : u8 {
    Connect,
    Delete,
    Get,
    Head,
    Options,
    Patch,
    Post,
    Put,
    Other,
};
WEBCOMMON_API RequestMethod request_method_from_http(StringView method);

enum class ActionType : u8 {
    Block,
    Redirect,
    Allow,
    UpgradeScheme,
    ModifyHeaders,
    AllowAllRequests,
};

enum class DomainType : u8 {
    Any,
    FirstParty,
    ThirdParty,
};

struct HeaderOperation {
    enum class Kind : u8 {
        Append,
        Set,
        Remove,
    };
    String header;
    Kind kind { Kind::Set };
    Optional<String> value;
};

// A rule as the browser checked it. The parts that only matter once a rule matched, such as where it redirects, stay
// JSON until then.
struct WEBCOMMON_API Rule {
    i32 id { 0 };
    i32 priority { 1 };
    ActionType action { ActionType::Block };
    // The action object, for redirect and modifyHeaders rules.
    Optional<String> action_json;
    bool redirects_to_extension { false };

    Optional<String> url_filter;
    Optional<String> regex_filter;
    bool is_case_sensitive { false };
    Vector<String> initiator_domains;
    Vector<String> excluded_initiator_domains;
    Vector<String> request_domains;
    Vector<String> excluded_request_domains;
    // Masks of ResourceType and RequestMethod bits; zero for none given.
    u16 resource_types { 0 };
    u16 excluded_resource_types { 0 };
    u16 request_methods { 0 };
    u16 excluded_request_methods { 0 };
    DomainType domain_type { DomainType::Any };
    // The rule applies only to some tabs, which no request the browser checks belongs to.
    bool only_for_some_tabs { false };
    // condition.responseHeaders and excludedResponseHeaders, which the browser checks once the headers arrived.
    Optional<String> response_header_condition_json;

    // A rule whose action cannot make a request go somewhere else or change what it carries: Chrome lets extensions add
    // more of those.
    bool is_safe() const;
    // What the rule applies to when it names no resource types: all but top-level documents.
    u16 effective_resource_types() const;
};

// Reads and checks a rule as Chrome would, with an error in Chrome's words for one it would refuse.
WEBCOMMON_API ErrorOr<Rule, String> parse_rule(JsonValue const&);

// https://developer.chrome.com/docs/extensions/reference/api/declarativeNetRequest#method-isRegexSupported: the browser
// takes the regular expressions of RE2, which Chrome uses, in so far as JavaScript's mean the same.
enum class RegexSupport : u8 {
    Supported,
    SyntaxError,
    MemoryLimitExceeded,
};
WEBCOMMON_API RegexSupport regex_support(StringView regex, bool is_case_sensitive);

// The lower-case domain of a list entry in canonical form, or nothing for one that is not.
WEBCOMMON_API Optional<String> canonical_domain(StringView);

}
