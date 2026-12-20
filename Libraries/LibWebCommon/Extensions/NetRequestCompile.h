/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/Span.h>
#include <LibWebCommon/Export.h>
#include <LibWebCommon/Extensions/NetRequestRule.h>

namespace Web::Extensions::NetRequest {

struct WEBCOMMON_API ExtensionRuleSources {
    String extension_id;
    // An extension with only "declarativeNetRequestWithHostAccess" needs access to a host for any of its rules to apply
    // there; others need it for redirects and changes of headers only.
    bool needs_host_access_for_all_actions { false };
    // The match patterns of the hosts the extension may access.
    Vector<String> host_permissions;
    struct Source {
        String ruleset_id;
        Vector<Rule> rules;
    };
    Vector<Source> sources;
};

// Extensions installed later come first: Chrome lets the most recent one win where two would redirect a request.
WEBCOMMON_API ErrorOr<ByteBuffer> compile_rules(ReadonlySpan<ExtensionRuleSources>);

struct WEBCOMMON_API MatchedRule {
    String extension_id;
    String ruleset_id;
    i32 rule_id { 0 };
    ActionType action { ActionType::Block };
};

}
