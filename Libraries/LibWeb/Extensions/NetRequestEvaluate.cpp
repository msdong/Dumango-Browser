/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/HashMap.h>
#include <AK/QuickSort.h>
#include <LibHTTP/HeaderList.h>
#include <LibWebCommon/Extensions/NetRequestFormat.h>
#include <LibWeb/Extensions/NetRequestIndex.h>
#include <LibURL/Parser.h>
#include <LibWebCommon/Extensions/MatchPattern.h>

// https://developer.chrome.com/docs/extensions/reference/api/declarativeNetRequest#matching-algorithm
namespace Web::Extensions::NetRequest {

namespace F = Format;
using Format::Context;
using Format::View;

static bool is_filtered_scheme(URL::URL const& url)
{
    return first_is_one_of(url.scheme(), "http"sv, "https"sv, "ws"sv, "wss"sv);
}

static Optional<String> registrable_domain_or_host(URL::Host const& host)
{
    if (auto domain = host.registrable_domain(); domain.has_value())
        return domain;
    return host.serialize();
}

Optional<Context> Matcher::context_for(URL::URL const& url, Optional<URL::Origin> const& initiator, ResourceType type, RequestMethod method) const
{
    if (!is_filtered_scheme(url) || !url.host().has_value())
        return {};
    auto serialized = url.serialize(URL::ExcludeFragment::Yes);
    auto host = url.serialized_host();
    auto host_start = serialized.bytes_as_string_view().find(host, url.scheme().length() + 3).value_or(0);
    Context context { url, serialized, serialized.to_ascii_lowercase(), { host_start, host_start + host.length() }, MUST(String::from_utf8(host)).to_ascii_lowercase(), {}, false, type, method };
    if (initiator.has_value() && !initiator->is_opaque()) {
        context.initiator_host = initiator->host().serialize().to_ascii_lowercase();
        context.third_party = registrable_domain_or_host(*url.host()) != registrable_domain_or_host(initiator->host());
    }
    return context;
}

// Within one extension, the rule of the highest priority wins, and of equal ones the one whose action comes first here.
static u8 action_rank(ActionType action)
{
    switch (action) {
    case ActionType::Allow:
        return 5;
    case ActionType::AllowAllRequests:
        return 4;
    case ActionType::Block:
        return 3;
    case ActionType::UpgradeScheme:
        return 2;
    case ActionType::Redirect:
        return 1;
    case ActionType::ModifyHeaders:
        return 0;
    }
    VERIFY_NOT_REACHED();
}

static bool extension_may_access(View const& view, u32 extension, URL::URL const& url)
{
    auto list = view.extension_field(extension, F::HostPermissions);
    auto count = view.word(list);
    for (u32 i = 0; list != 0 && i < count; ++i) {
        if (::Web::Extensions::match_pattern_matches(view.string(view.word(list + 1 + i)), url))
            return true;
    }
    return false;
}

namespace {

struct Best {
    i32 priority { -1 };
    u8 rank { 0 };
    u32 rule { 0 };
};

}

static ActionType action_of(View const& view, u32 rule)
{
    return static_cast<ActionType>(view.rule_field(rule, F::Flags) & F::action_mask);
}

static u32 extension_of(View const& view, u32 rule)
{
    return view.rule_field(rule, F::Flags) >> F::extension_shift;
}

static MatchedRule matched_rule(View const& view, u32 rule)
{
    auto extension_id = view.string(view.extension_field(extension_of(view, rule), F::ExtensionId));
    auto ruleset = view.string(view.rule_field(rule, F::Ruleset));
    return { MUST(String::from_utf8(extension_id)), MUST(String::from_utf8(ruleset)), static_cast<i32>(view.rule_field(rule, F::Id)), action_of(view, rule) };
}

static bool needs_host_access(View const& view, u32 rule, ActionType action)
{
    if (action == ActionType::Redirect || action == ActionType::ModifyHeaders)
        return true;
    return view.extension_field(extension_of(view, rule), F::ExtensionFlags) & F::needs_host_access_for_all_actions;
}

static Optional<URL::URL> upgraded(URL::URL const& url)
{
    if (url.scheme() != "http"sv && url.scheme() != "ws"sv)
        return {};
    auto serialized = url.serialize();
    auto secure = MUST(String::formatted("{}s{}", url.scheme(), serialized.bytes_as_string_view().substring_view(url.scheme().length())));
    return URL::Parser::basic_parse(secure);
}

Outcome Matcher::evaluate(RequestDetails const& request) const
{
    Outcome outcome;
    auto context = context_for(request.url, request.initiator, request.type, request.method);
    if (!context.has_value())
        return outcome;
    View view { m_bytes };
    auto extension_count = view.header(F::ExtensionCount);
    Vector<Best> best;
    best.resize(extension_count);
    Vector<u32> header_rules;

    Optional<URL::URL> initiator_url;
    if (request.initiator.has_value() && !request.initiator->is_opaque())
        initiator_url = URL::Parser::basic_parse(request.initiator->serialize());
    // NB: Redirects and changes of headers need access to the request's host, and to its initiator's unless it is a
    //     navigation of the whole tab.
    auto may_act = [&](u32 rule, ActionType action) {
        if (!needs_host_access(view, rule, action))
            return true;
        auto extension = extension_of(view, rule);
        if (!extension_may_access(view, extension, request.url))
            return false;
        return request.type == ResourceType::MainFrame || !initiator_url.has_value() || extension_may_access(view, extension, *initiator_url);
    };

    for_each_candidate(*context, [&](u32 rule) {
        auto extension = extension_of(view, rule);
        if (extension >= extension_count || !rule_matches(rule, *context))
            return;
        auto action = action_of(view, rule);
        if (!may_act(rule, action))
            return;
        if (action == ActionType::ModifyHeaders) {
            header_rules.append(rule);
            return;
        }
        auto priority = static_cast<i32>(view.rule_field(rule, F::Priority));
        auto rank = action_rank(action);
        auto& current = best[extension];
        if (priority > current.priority || (priority == current.priority && rank > current.rank))
            current = { priority, rank, rule };
    });

    // An allowAllRequests rule that matched a document lets all requests made in it through, unless rules of a higher
    // priority match them.
    Vector<i32> allow_all;
    allow_all.resize(extension_count);
    allow_all.fill(-1);
    if (view.header(F::AllowAllRequestsCount) != 0 && request.type != ResourceType::MainFrame) {
        auto consider = [&](Optional<URL::URL> const& document, ResourceType type) {
            if (!document.has_value())
                return;
            auto document_context = context_for(*document, {}, type, RequestMethod::Get);
            if (!document_context.has_value())
                return;
            for_each_candidate(*document_context, [&](u32 rule) {
                auto extension = extension_of(view, rule);
                if (action_of(view, rule) != ActionType::AllowAllRequests || extension >= extension_count || !rule_matches(rule, *document_context))
                    return;
                allow_all[extension] = max(allow_all[extension], static_cast<i32>(view.rule_field(rule, F::Priority)));
            });
        };
        consider(request.top_level_document, ResourceType::MainFrame);
        if (request.frame_document.has_value() && (!request.top_level_document.has_value() || !request.frame_document->equals(*request.top_level_document, URL::ExcludeFragment::Yes)))
            consider(request.frame_document, ResourceType::SubFrame);
    }

    Vector<i32> allow_priority;
    allow_priority.resize(extension_count);
    allow_priority.fill(-1);
    Vector<u32> blocking;
    Vector<u32> redirecting;
    for (u32 extension = 0; extension < extension_count; ++extension) {
        auto const& current = best[extension];
        if (allow_all[extension] >= 0 && allow_all[extension] >= current.priority) {
            allow_priority[extension] = allow_all[extension];
            outcome.decisions.append({ static_cast<u16>(extension), allow_all[extension], true });
            continue;
        }
        if (current.priority < 0)
            continue;
        auto action = action_of(view, current.rule);
        bool allows = action == ActionType::Allow || action == ActionType::AllowAllRequests;
        outcome.decisions.append({ static_cast<u16>(extension), current.priority, allows });
        if (allows) {
            allow_priority[extension] = current.priority;
            outcome.matched.append(matched_rule(view, current.rule));
        } else if (action == ActionType::Block) {
            blocking.append(current.rule);
        } else {
            redirecting.append(current.rule);
        }
    }

    // Across extensions, a block wins over a redirect, which wins over an allow.
    if (!blocking.is_empty()) {
        outcome.kind = Outcome::Kind::Block;
        for (auto rule : blocking)
            outcome.matched.append(matched_rule(view, rule));
        return outcome;
    }
    for (auto rule : redirecting) {
        auto flags = view.rule_field(rule, F::Flags);
        Optional<URL::URL> target;
        if (action_of(view, rule) == ActionType::UpgradeScheme) {
            target = upgraded(request.url);
        } else {
            Optional<Vector<String>> captures;
            if (flags & F::is_regex)
                captures = regex_captures(view.rule_field(rule, F::RegexIndex), context->serialized);
            auto extension_id = view.string(view.extension_field(extension_of(view, rule), F::ExtensionId));
            target = redirect_target(view.string(view.rule_field(rule, F::Action)), request.url, extension_id, captures);
        }
        if (!target.has_value() || target->equals(request.url))
            continue;
        outcome.kind = Outcome::Kind::Redirect;
        outcome.redirect_url = move(target);
        outcome.redirect_is_extension_file = outcome.redirect_url->scheme() == "dumango-extension"sv;
        outcome.matched.append(matched_rule(view, rule));
        break;
    }
    if (outcome.kind == Outcome::Kind::None && any_of(outcome.decisions, [](auto const& decision) { return decision.allows; }))
        outcome.kind = Outcome::Kind::Allow;

    // https://developer.chrome.com/docs/extensions/reference/api/declarativeNetRequest#implementation-details: a header
    // that a rule set or removed stays as it is; one that a rule appended to only gets more appended.
    quick_sort(header_rules, [&](u32 a, u32 b) {
        auto extension_a = extension_of(view, a);
        auto extension_b = extension_of(view, b);
        if (extension_a != extension_b)
            return extension_a < extension_b;
        return view.rule_field(a, F::Priority) > view.rule_field(b, F::Priority);
    });
    HashMap<String, u8> request_state;
    HashMap<String, u8> response_state;
    for (auto rule : header_rules) {
        auto priority = static_cast<i32>(view.rule_field(rule, F::Priority));
        if (priority <= allow_priority[extension_of(view, rule)])
            continue;
        bool used = false;
        auto json = view.string(view.rule_field(rule, F::Action));
        for (bool is_request : { true, false }) {
            auto& state = is_request ? request_state : response_state;
            auto& operations = is_request ? outcome.request_headers : outcome.response_headers;
            for (auto& operation : header_operations(json, is_request)) {
                auto current = state.get(operation.header).value_or(0);
                if (current == 2 || (current == 1 && operation.kind != HeaderOperation::Kind::Append))
                    continue;
                state.set(operation.header, operation.kind == HeaderOperation::Kind::Append ? 1 : 2);
                operations.append(move(operation));
                used = true;
            }
        }
        if (used)
            outcome.matched.append(matched_rule(view, rule));
    }
    return outcome;
}

Optional<MatchedRule> Matcher::block_by_response_headers(RequestDetails const& request, Outcome const& outcome, HTTP::HeaderList const& headers) const
{
    View view { m_bytes };
    auto count = view.header(F::ResponseRuleCount);
    if (count == 0)
        return {};
    auto context = context_for(request.url, request.initiator, request.type, request.method);
    if (!context.has_value())
        return {};
    auto at = view.header(F::ResponseRulesAt);
    for (u32 i = 0; i < count; ++i) {
        auto rule = view.word(at + i);
        if (rule >= view.header(F::RuleCount) || action_of(view, rule) != ActionType::Block || !rule_matches(rule, *context))
            continue;
        auto extension = extension_of(view, rule);
        if (needs_host_access(view, rule, ActionType::Block) && !extension_may_access(view, extension, request.url))
            continue;
        auto priority = static_cast<i32>(view.rule_field(rule, F::Priority));
        if (any_of(outcome.decisions, [&](auto const& decision) { return decision.extension == extension && decision.allows && decision.priority >= priority; }))
            continue;
        if (!response_headers_match(view.string(view.rule_field(rule, F::ResponseHeaderCondition)), headers))
            continue;
        return matched_rule(view, rule);
    }
    return {};
}

}
