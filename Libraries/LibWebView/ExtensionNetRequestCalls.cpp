/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/HashTable.h>
#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <LibWebView/Application.h>
#include <LibWebView/ExtensionNetRequest.h>
#include <LibWebView/Extensions.h>

// https://developer.chrome.com/docs/extensions/reference/api/declarativeNetRequest: the methods an extension calls.
namespace WebView {

using namespace Web::Extensions::NetRequest;

static constexpr size_t maximum_disabled_static_rules = 5000;

static Vector<i32> wanted_ids(JsonValue const& argument)
{
    Vector<i32> ids;
    if (!argument.is_object())
        return ids;
    if (auto list = argument.as_object().get_array("ruleIds"sv); list.has_value()) {
        for (auto const& value : list->values()) {
            if (auto id = value.get_i32(); id.has_value())
                ids.append(*id);
        }
    }
    return ids;
}

static bool wants_filter(JsonValue const& argument)
{
    return argument.is_object() && argument.as_object().has_array("ruleIds"sv);
}

ErrorOr<void, String> ExtensionNetRequest::update_static_rules(String const& extension_id, JsonValue const& argument)
{
    if (!argument.is_object())
        return "The options must be an object."_string;
    auto const& options = argument.as_object();
    auto ruleset = options.get_string("rulesetId"sv);
    auto extension = Application::extension_store().find(extension_id);
    if (!ruleset.has_value() || !extension.has_value() || !any_of(extension->manifest.rule_resources, [&](auto const& resource) { return resource.id == *ruleset; }))
        return "Invalid ruleset id."_string;
    auto ids_for = [&](StringView key) {
        Vector<i32> ids;
        if (auto list = options.get_array(key); list.has_value()) {
            for (auto const& value : list->values()) {
                if (auto id = value.get_i32(); id.has_value())
                    ids.append(*id);
            }
        }
        return ids;
    };
    auto& current_state = state(extension_id);
    auto disabled = current_state.disabled_static_rules.get(*ruleset).value_or({});
    auto enable = ids_for("enableRuleIds"sv);
    disabled.remove_all_matching([&](i32 id) { return enable.contains_slow(id); });
    for (auto id : ids_for("disableRuleIds"sv)) {
        if (!disabled.contains_slow(id))
            disabled.append(id);
    }
    size_t total = disabled.size();
    for (auto const& [other, ids] : current_state.disabled_static_rules)
        total += other == *ruleset ? 0 : ids.size();
    if (total > maximum_disabled_static_rules)
        return "The number of disabled static rules exceeds the limit."_string;
    if (disabled.is_empty())
        current_state.disabled_static_rules.remove(*ruleset);
    else
        current_state.disabled_static_rules.set(*ruleset, move(disabled));
    (void)save(extension_id, current_state);
    rules_did_change();
    return {};
}

ErrorOr<JsonValue, String> ExtensionNetRequest::matched_rules(String const& extension_id, JsonValue const& argument)
{
    auto extension = Application::extension_store().find(extension_id);
    if (!extension.has_value() || !(extension->manifest.has_permission("declarativeNetRequestFeedback"sv) || extension->manifest.has_permission("activeTab"sv)))
        return "The extension needs the \"declarativeNetRequestFeedback\" permission."_string;
    // NB: Without the feedback permission, Chrome lists only the matches of a tab that activeTab granted; the browser
    //     asks for the tab then, as Chrome does.
    Optional<u64> tab_filter;
    Optional<i64> min_time;
    if (argument.is_object()) {
        if (auto tab = argument.as_object().get_integer<i64>("tabId"sv); tab.has_value() && *tab >= 0)
            tab_filter = static_cast<u64>(*tab);
        if (auto time = argument.as_object().get_double_with_precision_loss("minTimeStamp"sv); time.has_value())
            min_time = static_cast<i64>(*time);
    }
    if (!extension->manifest.has_permission("declarativeNetRequestFeedback"sv) && !tab_filter.has_value())
        return "The tabId must be given without the \"declarativeNetRequestFeedback\" permission."_string;
    JsonArray infos;
    auto now = UnixDateTime::now();
    if (auto matches = m_matches.get(extension_id); matches.has_value()) {
        for (auto const& match : *matches) {
            if (now - match.time > AK::Duration::from_seconds(300))
                continue;
            if (tab_filter.has_value() && match.tab_id != tab_filter)
                continue;
            if (min_time.has_value() && match.time.milliseconds_since_epoch() < *min_time)
                continue;
            JsonObject rule;
            rule.set("ruleId"sv, match.rule_id);
            rule.set("rulesetId"sv, match.ruleset_id);
            JsonObject info;
            info.set("rule"sv, move(rule));
            info.set("tabId"sv, match.tab_id.has_value() ? static_cast<i64>(*match.tab_id) : -1);
            info.set("timeStamp"sv, static_cast<double>(match.time.milliseconds_since_epoch()));
            infos.must_append(move(info));
        }
    }
    JsonObject result;
    result.set("rulesMatchedInfo"sv, move(infos));
    return JsonValue { move(result) };
}

void ExtensionNetRequest::handle_call(String const& extension_id, StringView method, JsonValue const& argument, Reply reply)
{
    auto extension = Application::extension_store().find(extension_id);
    if (!extension.has_value() || !(extension->manifest.has_permission("declarativeNetRequest"sv) || extension->manifest.has_permission("declarativeNetRequestWithHostAccess"sv)))
        return reply({}, "Die Erweiterung hat keine Berechtigung für declarativeNetRequest"_string);

    auto done = [&](ErrorOr<void, String> result) {
        if (result.is_error())
            return reply({}, result.release_error());
        reply("null"_string, {});
    };
    auto rules_json = [&](Vector<StoredRule> const& rules) {
        auto filter = wants_filter(argument);
        HashTable<i32> ids;
        for (auto id : wanted_ids(argument))
            ids.set(id);
        JsonArray list;
        for (auto const& stored : rules) {
            if (!filter || ids.contains(stored.rule.id))
                list.must_append(stored.json);
        }
        reply(list.serialized(), {});
    };

    if (method == "updateDynamicRules"sv)
        return done(update_rules(extension_id, argument, false));
    if (method == "updateSessionRules"sv)
        return done(update_rules(extension_id, argument, true));
    if (method == "getDynamicRules"sv)
        return rules_json(state(extension_id).dynamic_rules);
    if (method == "getSessionRules"sv)
        return rules_json(state(extension_id).session_rules);
    if (method == "updateEnabledRulesets"sv)
        return done(update_enabled_rulesets(extension_id, argument));
    if (method == "getEnabledRulesets"sv) {
        JsonArray ids;
        for (auto const& id : enabled_rulesets(extension_id, state(extension_id)))
            ids.must_append(id);
        return reply(ids.serialized(), {});
    }
    if (method == "updateStaticRules"sv)
        return done(update_static_rules(extension_id, argument));
    if (method == "getDisabledRuleIds"sv) {
        JsonArray ids;
        if (auto ruleset = argument.is_object() ? argument.as_object().get_string("rulesetId"sv) : Optional<String const&> {}; ruleset.has_value()) {
            if (auto disabled = state(extension_id).disabled_static_rules.get(*ruleset); disabled.has_value()) {
                for (auto id : *disabled)
                    ids.must_append(id);
            }
        }
        return reply(ids.serialized(), {});
    }
    if (method == "getAvailableStaticRuleCount"sv) {
        size_t used = 0;
        for (auto const& id : enabled_rulesets(extension_id, state(extension_id)))
            used += static_rules(extension_id, id).size();
        auto limit = guaranteed_minimum_static_rules + 300000;
        return reply(String::number(used >= limit ? 0 : limit - used), {});
    }
    if (method == "isRegexSupported"sv) {
        auto regex = argument.is_object() ? argument.as_object().get_string("regex"sv) : Optional<String const&> {};
        if (!regex.has_value())
            return reply({}, "The options need a \"regex\"."_string);
        auto case_sensitive = argument.as_object().get_bool("isCaseSensitive"sv).value_or(false);
        JsonObject result;
        switch (regex_support(*regex, case_sensitive)) {
        case RegexSupport::Supported:
            result.set("isSupported"sv, true);
            break;
        case RegexSupport::SyntaxError:
            result.set("isSupported"sv, false);
            result.set("reason"sv, "syntaxError"sv);
            break;
        case RegexSupport::MemoryLimitExceeded:
            result.set("isSupported"sv, false);
            result.set("reason"sv, "memoryLimitExceeded"sv);
            break;
        }
        return reply(result.serialized(), {});
    }
    if (method == "getMatchedRules"sv) {
        auto result = matched_rules(extension_id, argument);
        if (result.is_error())
            return reply({}, result.release_error());
        return reply(result.value().serialized(), {});
    }
    if (method == "setExtensionActionOptions"sv) {
        if (!argument.is_object())
            return reply({}, "The options must be an object."_string);
        auto& current_state = state(extension_id);
        if (auto badge = argument.as_object().get_bool("displayActionCountAsBadgeText"sv); badge.has_value() && *badge != current_state.count_as_badge) {
            current_state.count_as_badge = *badge;
            (void)save(extension_id, current_state);
            rules_did_change();
        }
        if (auto update = argument.as_object().get_object("tabUpdate"sv); update.has_value()) {
            auto tab = update->get_integer<i64>("tabId"sv);
            auto increment = update->get_integer<i64>("increment"sv);
            if (tab.has_value() && *tab >= 0 && increment.has_value()) {
                auto& count = m_action_counts.ensure(extension_id).ensure(static_cast<u64>(*tab));
                auto next = static_cast<i64>(count) + *increment;
                count = next < 0 ? 0 : static_cast<u32>(min<i64>(next, NumericLimits<u32>::max()));
                action_counts_did_change();
            }
        }
        return reply("null"_string, {});
    }
    reply({}, MUST(String::formatted("declarativeNetRequest.{} wird noch nicht unterstützt", method)));
}

}
