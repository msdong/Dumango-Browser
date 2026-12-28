/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteString.h>
#include <AK/Function.h>
#include <AK/HashMap.h>
#include <AK/JsonValue.h>
#include <AK/Time.h>
#include <LibCore/ImmutableSharedBuffer.h>
#include <LibCore/Timer.h>
#include <LibWebCommon/Extensions/NetRequestCompile.h>
#include <LibWebView/Export.h>
#include <LibWebView/Forward.h>

// https://developer.chrome.com/docs/extensions/reference/api/declarativeNetRequest: the rules of each extension, from
// its rulesets and the dynamic and session rules it adds, which the browser compiles into one table that it gives to
// the processes showing web pages of normal windows.
namespace WebView {

class WEBVIEW_API ExtensionNetRequest {
    AK_MAKE_NONCOPYABLE(ExtensionNetRequest);

public:
    AK_ALLOC_WITH_KMALLOC;

    static NonnullOwnPtr<ExtensionNetRequest> create(ByteString storage_directory);
    ~ExtensionNetRequest();

    using Reply = Function<void(Optional<String> result_json, String error)>;
    void handle_call(String const& extension_id, StringView method, JsonValue const& argument, Reply);

    // The compiled rules, empty when no extension has any.
    Core::ImmutableSharedBuffer const& rules() const { return m_rules; }
    // Whether the processes should report the rules that matched, which some extensions count or ask for.
    bool wants_matches() const { return m_wants_matches; }

    void extensions_did_change();
    void forget_extension(StringView extension_id);
    bool has_saved_state(StringView extension_id) const;
    void did_match_rules(Optional<u64> tab_id, Vector<Web::Extensions::NetRequest::MatchedRule> const&);
    void tab_did_navigate(u64 tab_id);

    // The number shown on an extension's button that asked for its blocked requests to be counted.
    Optional<u32> action_count(StringView extension_id, u64 tab_id) const;
    void for_each_action_count(StringView extension_id, Function<void(u64 tab_id, u32 count)> const&) const;
    Function<void()> on_rules_changed;
    Function<void(String const& extension_id)> on_action_count_changed;

private:
    explicit ExtensionNetRequest(ByteString storage_directory);

    struct StoredRule {
        JsonValue json;
        Web::Extensions::NetRequest::Rule rule;
    };
    struct State {
        bool loaded { false };
        Optional<Vector<String>> enabled_rulesets;
        HashMap<String, Vector<i32>> disabled_static_rules;
        Vector<StoredRule> dynamic_rules;
        Vector<StoredRule> session_rules;
        bool count_as_badge { false };
    };
    State& state(String const& extension_id);
    ErrorOr<void> save(String const& extension_id, State const&) const;
    ByteString file_for(StringView extension_id) const;
    Vector<String> enabled_rulesets(String const& extension_id, State&) const;
    Vector<Web::Extensions::NetRequest::Rule> const& static_rules(String const& extension_id, StringView ruleset_id);
    ErrorOr<void, String> update_rules(String const& extension_id, JsonValue const& argument, bool session);
    ErrorOr<void, String> update_enabled_rulesets(String const& extension_id, JsonValue const& argument);
    ErrorOr<void, String> update_static_rules(String const& extension_id, JsonValue const& argument);
    ErrorOr<JsonValue, String> matched_rules(String const& extension_id, JsonValue const& argument);
    void rules_did_change();
    void rebuild();
    ByteString cache_path(bool previous) const;
    Optional<ByteBuffer> cache_key(Vector<InstalledExtension const*> const&);
    Optional<Core::ImmutableSharedBuffer> read_cache(ReadonlyBytes key) const;
    void write_cache(ReadonlyBytes key, ReadonlyBytes rules) const;
    // NB: The parsed static rules are only needed to compile; they go again when nothing has asked for them a while.
    void release_static_rules_later();
    RefPtr<Core::Timer> m_release_timer;

    ByteString m_storage_directory;
    HashMap<String, State> m_states;
    HashMap<String, Vector<Web::Extensions::NetRequest::Rule>> m_static_rules;
    Core::ImmutableSharedBuffer m_rules;
    bool m_wants_matches { false };
    bool m_rebuild_pending { false };
    // NB: Counting every blocked request redraws the toolbar at most a few times a second.
    void action_counts_did_change();
    RefPtr<Core::Timer> m_action_count_timer;

    struct Match {
        i32 rule_id;
        String ruleset_id;
        Optional<u64> tab_id;
        UnixDateTime time;
    };
    HashMap<String, Vector<Match>> m_matches;
    HashMap<String, HashMap<u64, u32>> m_action_counts;
};

}
