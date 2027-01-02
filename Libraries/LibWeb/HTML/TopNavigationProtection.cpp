/*
 * Copyright (c) 2027-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibURL/Origin.h>
#include <LibURL/URL.h>
#include <LibWeb/DOM/Document.h>
#include <LibWeb/HTML/Navigable.h>
#include <LibWeb/HTML/TopNavigationProtection.h>
#include <LibWeb/HTML/Window.h>

namespace Web::HTML {

bool may_navigate_its_top_level_page(DOM::Document const& source_document, Navigable const& source, Navigable const& target, URL::URL const& url)
{
    // Only a page that embeds the source is protected. A popup is a page of its own, which its opener may navigate.
    if (!target.is_top_level_traversable() || &source == &target || !target.is_ancestor_of(source))
        return true;

    // The user has used the frame, by a click or a key press. That covers links and buttons in it.
    if (auto window = source_document.window(); window && window->has_sticky_activation())
        return true;

    auto target_origin = target.active_document_origin();
    if (!target_origin.has_value())
        return true;

    // The page stays on its own site, which is how a login or a payment in a frame returns to the page.
    if (target_origin->is_same_site(url.origin()))
        return true;

    // A frame of the page's own origin speaks for the page. The page also speaks through the sandbox attribute of an
    // iframe that explicitly allows this, but a page that may not navigate the top itself can't pass that on.
    // NB: The attribute is asked and not the sandbox of the document, which the document can choose itself through the
    //     Content-Security-Policy header.
    for (auto const* navigable = &source; navigable; navigable = navigable->parent().ptr()) {
        if (navigable == &target)
            return true;
        if (auto origin = navigable->active_document_origin(); origin.has_value() && origin->is_same_origin(*target_origin))
            return true;
        auto sandboxing_flags = navigable->container_iframe_sandboxing_flag_set();
        if (is_empty(sandboxing_flags) || has_flag(sandboxing_flags, SandboxingFlagSet::SandboxedTopLevelNavigationWithoutUserActivation))
            return false;
    }
    return true;
}

bool may_navigate_frame(DOM::Document const& source_document, Navigable const& source, Navigable const& target)
{
    if (target.is_top_level_traversable() || &source == &target || source.is_ancestor_of(target))
        return true;

    for (auto const* navigable = &target; navigable; navigable = navigable->parent().ptr()) {
        if (auto origin = navigable->active_document_origin(); origin.has_value() && origin->is_same_origin(source_document.origin()))
            return true;
    }
    return false;
}

}
