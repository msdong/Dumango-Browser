/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/StringBuilder.h>
#include <LibWeb/Loader/ContentBlocker.h>
#include <LibWeb/Loader/ExtensionRulesLoading.h>

namespace Web {

using namespace Extensions::NetRequest;

static ResourceType resource_type_of(LoadRequest const& request)
{
    using Fetch::Infrastructure::Request;
    if (request.destination() == Request::Destination::Report)
        return ResourceType::CSPReport;
    switch (ContentBlocker::resource_type_from_fetch_metadata(request.destination(), request.initiator_type(), request.request_mode())) {
    case ContentBlocker::ResourceType::Document:
        return ResourceType::MainFrame;
    case ContentBlocker::ResourceType::Subdocument:
        return ResourceType::SubFrame;
    case ContentBlocker::ResourceType::Font:
        return ResourceType::Font;
    case ContentBlocker::ResourceType::Image:
        return ResourceType::Image;
    case ContentBlocker::ResourceType::Media:
        return ResourceType::Media;
    case ContentBlocker::ResourceType::Object:
        return ResourceType::Object;
    case ContentBlocker::ResourceType::Ping:
        return ResourceType::Ping;
    case ContentBlocker::ResourceType::Script:
        return ResourceType::Script;
    case ContentBlocker::ResourceType::Stylesheet:
        return ResourceType::Stylesheet;
    case ContentBlocker::ResourceType::WebSocket:
        return ResourceType::WebSocket;
    case ContentBlocker::ResourceType::XMLHttpRequest:
        return ResourceType::XMLHttpRequest;
    case ContentBlocker::ResourceType::Other:
        return ResourceType::Other;
    }
    VERIFY_NOT_REACHED();
}

Optional<ExtensionRulesVerdict> evaluate_extension_rules(LoadRequest const& request)
{
    auto matcher = Matcher::current();
    if (!matcher || !request.url().has_value())
        return {};
    auto const& url = *request.url();
    if (url.scheme() != "http"sv && url.scheme() != "https"sv)
        return {};
    // NB: Extensions see neither their own requests nor those of other extensions.
    auto const& initiator = request.initiator_origin();
    if (initiator.has_value() && !initiator->is_opaque() && initiator->scheme() == "dumango-extension"_string)
        return {};

    RequestDetails details;
    details.url = url;
    details.initiator = initiator;
    details.type = resource_type_of(request);
    details.method = request_method_from_http(request.method());
    details.top_level_document = request.top_level_creation_url();
    if (details.type != ResourceType::MainFrame)
        details.frame_document = request.source_url();
    auto outcome = matcher->evaluate(details);
    return ExtensionRulesVerdict { matcher.release_nonnull(), move(details), move(outcome) };
}

void report_extension_rule_matches(LoadRequest const& request, Vector<MatchedRule> const& matched)
{
    auto page = request.page();
    if (matched.is_empty() || !page || !report_matches())
        return;
    Vector<String> extension_ids;
    Vector<String> ruleset_ids;
    Vector<i32> rule_ids;
    Vector<u8> actions;
    for (auto const& rule : matched) {
        extension_ids.append(rule.extension_id);
        ruleset_ids.append(rule.ruleset_id);
        rule_ids.append(rule.rule_id);
        actions.append(to_underlying(rule.action));
    }
    page->client().page_did_match_extension_rules(move(extension_ids), move(ruleset_ids), move(rule_ids), move(actions));
}

NonnullRefPtr<HTTP::HeaderList> apply_header_operations(HTTP::HeaderList const& headers, ReadonlySpan<HeaderOperation> operations, bool request)
{
    auto result = HTTP::HeaderList::create(headers.headers());
    for (auto const& operation : operations) {
        switch (operation.kind) {
        case HeaderOperation::Kind::Remove:
            result->delete_(operation.header);
            break;
        case HeaderOperation::Kind::Set:
            result->set(HTTP::Header::isomorphic_encode(operation.header, operation.value.value_or({})));
            break;
        case HeaderOperation::Kind::Append: {
            auto value = operation.value.value_or({});
            auto existing = result->get(operation.header);
            if (!request || !existing.has_value()) {
                result->append(HTTP::Header::isomorphic_encode(operation.header, value));
                break;
            }
            // NB: Request headers carry one value list, which cookies separate by semicolons.
            auto separator = operation.header == "cookie"sv ? "; "sv : ", "sv;
            result->set(HTTP::Header::isomorphic_encode(operation.header, ByteString::formatted("{}{}{}", *existing, separator, value)));
            break;
        }
        }
    }
    return result;
}

NonnullRefPtr<HTTP::HeaderList> extension_redirect_headers(LoadRequest const& request, URL::URL const& location)
{
    auto headers = HTTP::HeaderList::create({
        { "Location"sv, location.serialize().to_byte_string() },
        { "Content-Length"sv, "0"sv },
        { "Cache-Control"sv, "no-store"sv },
        { "Non-Authoritative-Reason"sv, "WebRequest API"sv },
    });
    if (auto const& origin = request.initiator_origin(); origin.has_value() && !origin->is_opaque()) {
        headers->append({ "Access-Control-Allow-Origin"sv, origin->serialize().to_byte_string() });
        headers->append({ "Access-Control-Allow-Credentials"sv, "true"sv });
    }
    return headers;
}

}
