/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibWebView/CanonicalTraversable.h>
#include <LibWebView/HistoryOperationAuthorization.h>
#include <LibWebView/WebContentPage.h>

namespace WebView {

// Whether the page holds the document that child's container is in, and that document is parent's.
static bool holds_container_in(WebContentPage const& page, CanonicalNavigable const& child, Web::HTML::CrossProcessId parent_id)
{
    return child.reporting_page().ptr() == &page && child.parent() && child.parent()->id() == parent_id;
}

static bool may_create_navigable(WebContentPage const& page, Web::NavigableCreationHistoryOperationParameters const& parameters)
{
    // NB: The operation does nothing for a child that is gone.
    auto child = page.traversable().find(parameters.navigable_id);
    return !child.has_value() || holds_container_in(page, *child, parameters.parent_navigable_id);
}

static bool may_destroy_navigable(WebContentPage const& page, Web::NavigableDestructionHistoryOperationParameters const& parameters)
{
    auto const& traversable = page.traversable();
    if (auto child = traversable.find(parameters.navigable_id); child.has_value())
        return holds_container_in(page, *child, parameters.parent_navigable_id);

    // A child can be gone already, along with a document that another one replaced. Its nested history is then still the
    // page's to remove if the page holds the document that the history belongs to.
    auto parent = traversable.find(parameters.parent_navigable_id);
    if (!parent.has_value())
        return false;
    auto entries = traversable.session_history().get_session_history_entries(*parent);
    if (!entries.has_value())
        return false;
    for (auto const& entry : *entries) {
        auto const& document_state = *entry->document_state;
        if (document_state.id == parameters.parent_document_state_id)
            return document_state.document && document_state.document->host().ptr() == &page;
    }
    return false;
}

// A page that shows only frames of the tab cannot close the tab this way. Script there asks for it with
// did_request_close_of_traversable(), which checks whether it may.
static bool may_close_traversable(WebContentPage const& page)
{
    // NB: The page that showed the tab's document can have handed the tab to another process just before it asks.
    auto const& traversable = page.traversable();
    return traversable.hosts(traversable, page) || !traversable.page_hosts_any(page);
}

bool may_request_history_operation(WebContentPage const& page, Web::HistoryOperationParameters const& parameters)
{
    return parameters.visit(
        // Only the process hosting a navigable's active document appends its synchronous navigation steps.
        [&](Web::FinalizeSameDocumentNavigationHistoryOperationParameters const& parameters) {
            return page.hosted_navigable(parameters.navigable_id).has_value();
        },
        // Likewise, only that document's navigation API traverses its navigable's entries by key.
        [&](Web::NavigationAPITraverseHistoryOperationParameters const& parameters) {
            return page.hosted_navigable(parameters.navigable_id).has_value();
        },
        // A traversal resumes without the checks it passed before that document's navigate event intercepted it.
        [&](Web::ResumeTraverseHistoryOperationParameters const& parameters) {
            return page.hosted_navigable(parameters.navigable_id).has_value();
        },
        [&](Web::NavigableCreationHistoryOperationParameters const& parameters) {
            return may_create_navigable(page, parameters);
        },
        [&](Web::NavigableDestructionHistoryOperationParameters const& parameters) {
            return may_destroy_navigable(page, parameters);
        },
        [&](Web::CloseTopLevelTraversableHistoryOperationParameters const&) {
            return may_close_traversable(page);
        },
        // The steps finalizing a navigation check themselves that the page hosts that navigation.
        [](Web::FinalizeCrossDocumentNavigationHistoryOperationParameters const&) { return true; },
        // Any document of a tab may reload it or move through its history. Sandboxing is checked as the step is applied.
        [](Web::ReloadHistoryOperationParameters const&) { return true; },
        [](Web::TraverseByDeltaHistoryOperationParameters const&) { return true; },
        [](Web::FlushSessionHistoryTraversalQueueOperationParameters const&) { return true; });
}

}
