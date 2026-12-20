/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/CharacterTypes.h>
#include <AK/JsonArray.h>
#include <AK/QuickSort.h>
#include <AK/Utf16String.h>
#include <LibRegex/ECMAScriptRegex.h>
#include <LibURL/Parser.h>
#include <LibWebCommon/Extensions/NetRequestRule.h>

namespace Web::Extensions::NetRequest {

static constexpr Array resource_type_names = {
    "main_frame"sv, "sub_frame"sv, "stylesheet"sv, "script"sv, "image"sv, "font"sv, "object"sv, "xmlhttprequest"sv,
    "ping"sv, "csp_report"sv, "media"sv, "websocket"sv, "webtransport"sv, "webbundle"sv, "other"sv
};
static_assert(resource_type_names.size() == resource_type_count);

static constexpr Array request_method_names = {
    "connect"sv, "delete"sv, "get"sv, "head"sv, "options"sv, "patch"sv, "post"sv, "put"sv, "other"sv
};

Optional<ResourceType> resource_type_from_string(StringView name)
{
    for (size_t i = 0; i < resource_type_names.size(); ++i) {
        if (resource_type_names[i] == name)
            return static_cast<ResourceType>(i);
    }
    return {};
}

StringView resource_type_name(ResourceType type)
{
    return resource_type_names[to_underlying(type)];
}

RequestMethod request_method_from_http(StringView method)
{
    for (size_t i = 0; i + 1 < request_method_names.size(); ++i) {
        if (method.equals_ignoring_ascii_case(request_method_names[i]))
            return static_cast<RequestMethod>(i);
    }
    return RequestMethod::Other;
}

bool Rule::is_safe() const
{
    return action == ActionType::Block || action == ActionType::Allow || action == ActionType::AllowAllRequests || action == ActionType::UpgradeScheme;
}

u16 Rule::effective_resource_types() const
{
    static constexpr u16 all = (1u << resource_type_count) - 1;
    if (resource_types != 0)
        return resource_types;
    return all & ~bit(ResourceType::MainFrame) & ~excluded_resource_types;
}

Optional<String> canonical_domain(StringView domain)
{
    if (domain.is_empty() || domain.length() > 253)
        return {};
    for (auto c : domain) {
        if (!is_ascii(c) || c == '/' || c == ':' || c == '*' || is_ascii_space(c))
            return {};
    }
    return MUST(String::from_utf8(domain)).to_ascii_lowercase();
}

RegexSupport regex_support(StringView regex, bool is_case_sensitive)
{
    if (regex.is_empty())
        return RegexSupport::SyntaxError;
    if (regex.length() > maximum_regex_length)
        return RegexSupport::MemoryLimitExceeded;
    // NB: RE2 has neither lookaround nor backreferences, so Chrome refuses them and so does the browser.
    for (size_t i = 0; i + 1 < regex.length(); ++i) {
        if (regex[i] == '\\') {
            if (is_ascii_digit(regex[i + 1]) && regex[i + 1] != '0')
                return RegexSupport::SyntaxError;
            ++i;
            continue;
        }
        if (regex[i] == '(' && regex[i + 1] == '?' && i + 2 < regex.length()) {
            auto next = regex[i + 2];
            if (next == '=' || next == '!' || (next == '<' && i + 3 < regex.length() && (regex[i + 3] == '=' || regex[i + 3] == '!')))
                return RegexSupport::SyntaxError;
        }
    }
    auto pattern = Utf16String::from_utf8_without_validation(regex);
    regex::ECMAScriptCompileFlags flags;
    flags.ignore_case = !is_case_sensitive;
    if (regex::ECMAScriptRegex::compile(pattern.utf16_view(), flags).is_error())
        return RegexSupport::SyntaxError;
    return RegexSupport::Supported;
}

static String error_for(i32 id, StringView message)
{
    return MUST(String::formatted("Rule with id {} {}", id, message));
}

static ErrorOr<Vector<String>, String> domain_list(JsonObject const& condition, StringView key, i32 id)
{
    Vector<String> domains;
    auto value = condition.get(key);
    if (!value.has_value())
        return domains;
    if (!value->is_array() || value->as_array().is_empty())
        return error_for(id, MUST(String::formatted("specifies an empty or invalid list for \"condition.{}\".", key)));
    for (auto const& entry : value->as_array().values()) {
        auto domain = entry.is_string() ? canonical_domain(entry.as_string()) : Optional<String> {};
        if (!domain.has_value())
            return error_for(id, MUST(String::formatted("specifies an incorrect value for \"condition.{}\".", key)));
        domains.append(domain.release_value());
    }
    // NB: Filter lists give tens of thousands of domains in one rule, so duplicates go after sorting, not by search.
    quick_sort(domains);
    Vector<String> unique;
    unique.ensure_capacity(domains.size());
    for (auto& domain : domains) {
        if (unique.is_empty() || unique.last() != domain)
            unique.unchecked_append(move(domain));
    }
    return unique;
}

static ErrorOr<u16, String> name_mask(JsonObject const& condition, StringView key, i32 id, bool methods)
{
    auto value = condition.get(key);
    if (!value.has_value())
        return 0;
    if (!value->is_array() || value->as_array().is_empty())
        return error_for(id, MUST(String::formatted("specifies an empty list for \"condition.{}\".", key)));
    u16 mask = 0;
    for (auto const& entry : value->as_array().values()) {
        if (!entry.is_string())
            return error_for(id, MUST(String::formatted("specifies an incorrect value for \"condition.{}\".", key)));
        Optional<size_t> index;
        if (methods) {
            auto found = request_method_names.first_index_of(entry.as_string().bytes_as_string_view());
            index = found;
        } else if (auto type = resource_type_from_string(entry.as_string()); type.has_value()) {
            index = to_underlying(*type);
        }
        if (!index.has_value())
            return error_for(id, MUST(String::formatted("specifies an incorrect value for \"condition.{}\".", key)));
        mask |= static_cast<u16>(1u << *index);
    }
    return mask;
}

static bool is_header_token(StringView name)
{
    if (name.is_empty())
        return false;
    for (auto c : name) {
        if (!is_ascii_alphanumeric(c) && !"!#$%&'*+-.^_`|~"sv.contains(c))
            return false;
    }
    return true;
}

// https://developer.chrome.com/docs/extensions/reference/api/declarativeNetRequest#type-HeaderOperation: request
// headers that extensions may append to.
static bool may_append_to_request_header(StringView header)
{
    static constexpr Array headers = {
        "accept"sv, "accept-encoding"sv, "accept-language"sv, "access-control-request-headers"sv, "cache-control"sv,
        "connection"sv, "content-language"sv, "cookie"sv, "forwarded"sv, "if-match"sv, "if-none-match"sv,
        "keep-alive"sv, "range"sv, "te"sv, "trailer"sv, "transfer-encoding"sv, "upgrade"sv, "user-agent"sv, "via"sv,
        "want-digest"sv, "x-forwarded-for"sv
    };
    return headers.contains_slow(header);
}

static ErrorOr<size_t, String> check_header_operations(JsonObject const& action, StringView key, i32 id, bool request)
{
    auto value = action.get(key);
    if (!value.has_value())
        return 0;
    if (!value->is_array() || value->as_array().is_empty())
        return error_for(id, MUST(String::formatted("must not provide an empty \"action.{}\" list.", key)));
    for (auto const& entry : value->as_array().values()) {
        if (!entry.is_object())
            return error_for(id, MUST(String::formatted("specifies an invalid \"action.{}\" entry.", key)));
        auto const& object = entry.as_object();
        auto header = object.get_string("header"sv);
        auto operation = object.get_string("operation"sv);
        auto header_value = object.get("value"sv);
        if (!header.has_value() || !is_header_token(*header))
            return error_for(id, "must specify a valid header name to be modified."sv);
        if (!operation.has_value() || !first_is_one_of(operation->bytes_as_string_view(), "append"sv, "set"sv, "remove"sv))
            return error_for(id, "specifies an invalid header operation."sv);
        bool is_remove = *operation == "remove"sv;
        if (is_remove == header_value.has_value() || (header_value.has_value() && !header_value->is_string()))
            return error_for(id, is_remove ? "must not provide a header value for a header to be removed."sv : "must provide a value for a header to be appended or set."sv);
        if (request && *operation == "append"sv && !may_append_to_request_header(header->to_ascii_lowercase()))
            return error_for(id, "specifies a request header that may not be appended to."sv);
    }
    return value->as_array().size();
}

static ErrorOr<void, String> check_redirect(JsonObject const& action, Rule& rule)
{
    auto redirect = action.get_object("redirect"sv);
    if (!redirect.has_value())
        return error_for(rule.id, "does not specify the value for \"action.redirect\" key."sv);
    size_t given = 0;
    if (auto url = redirect->get_string("url"sv); url.has_value()) {
        ++given;
        auto parsed = URL::Parser::basic_parse(*url);
        if (!parsed.has_value() || parsed->scheme() == "javascript"sv)
            return error_for(rule.id, "provides an invalid redirect url."sv);
    }
    if (auto path = redirect->get_string("extensionPath"sv); path.has_value()) {
        ++given;
        if (!path->starts_with('/'))
            return error_for(rule.id, "provides an invalid extension path."sv);
        rule.redirects_to_extension = true;
    }
    if (redirect->has_object("transform"sv))
        ++given;
    if (redirect->has_string("regexSubstitution"sv)) {
        ++given;
        if (!rule.regex_filter.has_value())
            return error_for(rule.id, "specifies \"action.redirect.regexSubstitution\" without \"condition.regexFilter\"."sv);
    }
    if (given != 1)
        return error_for(rule.id, "does not specify the value for \"action.redirect\" key."sv);
    return {};
}

ErrorOr<Rule, String> parse_rule(JsonValue const& value)
{
    if (!value.is_object())
        return "A rule must be an object."_string;
    auto const& object = value.as_object();
    Rule rule;
    auto id = object.get_i32("id"sv);
    if (!id.has_value() || *id < 1)
        return "Rules must have a positive integer id."_string;
    rule.id = *id;
    if (auto priority = object.get("priority"sv); priority.has_value()) {
        auto number = object.get_i32("priority"sv);
        if (!number.has_value() || *number < 1)
            return error_for(rule.id, "must have a positive priority."sv);
        rule.priority = *number;
    }

    auto action = object.get_object("action"sv);
    auto type = action.has_value() ? action->get_string("type"sv) : Optional<String> {};
    if (!type.has_value())
        return error_for(rule.id, "does not specify the value for \"action.type\" key."sv);
    if (*type == "block"sv)
        rule.action = ActionType::Block;
    else if (*type == "redirect"sv)
        rule.action = ActionType::Redirect;
    else if (*type == "allow"sv)
        rule.action = ActionType::Allow;
    else if (*type == "upgradeScheme"sv)
        rule.action = ActionType::UpgradeScheme;
    else if (*type == "modifyHeaders"sv)
        rule.action = ActionType::ModifyHeaders;
    else if (*type == "allowAllRequests"sv)
        rule.action = ActionType::AllowAllRequests;
    else
        return error_for(rule.id, "specifies an incorrect value for the \"action.type\" key."sv);

    auto condition = object.get_object("condition"sv);
    if (!condition.has_value())
        return error_for(rule.id, "does not specify the value for \"condition\" key."sv);
    if (auto filter = condition->get("urlFilter"sv); filter.has_value()) {
        if (!filter->is_string() || filter->as_string().is_empty() || !all_of(filter->as_string().bytes_as_string_view(), [](char c) { return is_ascii(c); }))
            return error_for(rule.id, "specifies an empty or non-ascii \"condition.urlFilter\"."sv);
        if (filter->as_string().starts_with_bytes("||*"sv))
            return error_for(rule.id, "specifies a \"condition.urlFilter\" that starts with \"||*\"."sv);
        rule.url_filter = filter->as_string();
    }
    if (auto filter = condition->get("regexFilter"sv); filter.has_value()) {
        if (rule.url_filter.has_value())
            return error_for(rule.id, "specifies both \"condition.urlFilter\" and \"condition.regexFilter\"."sv);
        if (!filter->is_string() || filter->as_string().is_empty())
            return error_for(rule.id, "specifies an empty \"condition.regexFilter\"."sv);
        rule.regex_filter = filter->as_string();
    }
    if (auto sensitive = condition->get("isUrlFilterCaseSensitive"sv); sensitive.has_value()) {
        if (!sensitive->is_bool())
            return error_for(rule.id, "specifies an incorrect value for \"condition.isUrlFilterCaseSensitive\"."sv);
        rule.is_case_sensitive = sensitive->as_bool();
    }
    if (rule.regex_filter.has_value()) {
        auto support = regex_support(*rule.regex_filter, rule.is_case_sensitive);
        if (support == RegexSupport::MemoryLimitExceeded)
            return error_for(rule.id, "specified a more complex regex than allowed as part of the \"regexFilter\" key."sv);
        if (support != RegexSupport::Supported)
            return error_for(rule.id, "specified an invalid regular expression in the \"regexFilter\" key."sv);
    }

    auto initiators_key = condition->has("initiatorDomains"sv) ? "initiatorDomains"sv : "domains"sv;
    auto excluded_initiators_key = condition->has("excludedInitiatorDomains"sv) ? "excludedInitiatorDomains"sv : "excludedDomains"sv;
    rule.initiator_domains = TRY(domain_list(*condition, initiators_key, rule.id));
    rule.excluded_initiator_domains = TRY(domain_list(*condition, excluded_initiators_key, rule.id));
    rule.request_domains = TRY(domain_list(*condition, "requestDomains"sv, rule.id));
    rule.excluded_request_domains = TRY(domain_list(*condition, "excludedRequestDomains"sv, rule.id));
    rule.resource_types = TRY(name_mask(*condition, "resourceTypes"sv, rule.id, false));
    rule.excluded_resource_types = TRY(name_mask(*condition, "excludedResourceTypes"sv, rule.id, false));
    if (rule.resource_types & rule.excluded_resource_types)
        return error_for(rule.id, "includes and excludes the same resource type."sv);
    if (rule.effective_resource_types() == 0)
        return error_for(rule.id, "excludes all resource types."sv);
    rule.request_methods = TRY(name_mask(*condition, "requestMethods"sv, rule.id, true));
    rule.excluded_request_methods = TRY(name_mask(*condition, "excludedRequestMethods"sv, rule.id, true));
    if (rule.request_methods & rule.excluded_request_methods)
        return error_for(rule.id, "includes and excludes the same request method."sv);

    if (auto domain_type = condition->get_string("domainType"sv); domain_type.has_value()) {
        if (*domain_type == "firstParty"sv)
            rule.domain_type = DomainType::FirstParty;
        else if (*domain_type == "thirdParty"sv)
            rule.domain_type = DomainType::ThirdParty;
        else
            return error_for(rule.id, "specifies an incorrect value for \"condition.domainType\"."sv);
    }
    if (auto tabs = condition->get("tabIds"sv); tabs.has_value()) {
        if (!tabs->is_array() || tabs->as_array().is_empty())
            return error_for(rule.id, "specifies an empty list for \"condition.tabIds\"."sv);
        rule.only_for_some_tabs = true;
    }
    if (condition->has("responseHeaders"sv) || condition->has("excludedResponseHeaders"sv)) {
        JsonObject headers;
        for (auto key : { "responseHeaders"sv, "excludedResponseHeaders"sv }) {
            auto list = condition->get(key);
            if (!list.has_value())
                continue;
            if (!list->is_array() || list->as_array().is_empty())
                return error_for(rule.id, MUST(String::formatted("specifies an empty list for \"condition.{}\".", key)));
            for (auto const& entry : list->as_array().values()) {
                if (!entry.is_object() || !entry.as_object().get_string("header"sv).has_value())
                    return error_for(rule.id, MUST(String::formatted("specifies an invalid \"condition.{}\" entry.", key)));
            }
            headers.set(key, *list);
        }
        rule.response_header_condition_json = headers.serialized();
    }

    if (rule.action == ActionType::AllowAllRequests) {
        auto frames = bit(ResourceType::MainFrame) | bit(ResourceType::SubFrame);
        if (rule.resource_types == 0 || (rule.resource_types & ~frames) != 0)
            return error_for(rule.id, "is an \"allowAllRequests\" rule that applies to resource types other than frames."sv);
    }
    if (rule.action == ActionType::Redirect) {
        TRY(check_redirect(*action, rule));
        rule.action_json = action->serialized();
    }
    if (rule.action == ActionType::ModifyHeaders) {
        auto request_count = TRY(check_header_operations(*action, "requestHeaders"sv, rule.id, true));
        auto response_count = TRY(check_header_operations(*action, "responseHeaders"sv, rule.id, false));
        if (request_count + response_count == 0)
            return error_for(rule.id, "does not specify the headers to modify."sv);
        rule.action_json = action->serialized();
    }
    return rule;
}

}
