/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Vector.h>
#include <LibWebView/Application.h>
#include <LibWebView/PushMessagesPrompt.h>
#include <LibWebView/ViewImplementation.h>

namespace WebView {

// The sites whose question the user turned away in this session: they are not asked again until the browser restarts,
// so a site that subscribes on each page cannot keep raising the question.
static Vector<URL::Origin>& sites_declined()
{
    static Vector<URL::Origin> sites;
    return sites;
}

void ask_to_enable_push_messages(ViewImplementation& view, URL::Origin const& origin, Function<void(bool)> on_answer)
{
    auto& settings = Application::settings();
    if (settings.push_messages_enabled()) {
        on_answer(true);
        return;
    }
    auto declined = sites_declined().find_first_index_if([&](auto const& site) { return site.is_same_origin(origin); }).has_value();
    if (declined || origin.is_opaque() || Application::the().is_banking_profile()) {
        on_answer(false);
        return;
    }

    PermissionPromptRequest request {
        .name = Web::Permissions::PermissionName::Notifications,
        .top_level_origin = origin,
        .kind = PermissionPromptKind::PushMessages,
    };
    view.request_permission_prompt(request, [origin, on_answer = move(on_answer)](Web::Permissions::PromptOutcome outcome) {
        switch (outcome) {
        case Web::Permissions::PromptOutcome::AllowAlways:
        case Web::Permissions::PromptOutcome::AllowOnce:
            Application::settings().set_push_messages_enabled(true);
            on_answer(true);
            return;
        case Web::Permissions::PromptOutcome::Block:
            sites_declined().append(origin);
            on_answer(false);
            return;
        default:
            // NB: Leaving the question decides nothing; the site may ask again.
            on_answer(false);
            return;
        }
    });
}

}
