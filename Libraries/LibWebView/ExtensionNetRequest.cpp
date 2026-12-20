/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/HashTable.h>
#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/LexicalPath.h>
#include <AK/QuickSort.h>
#include <LibCore/File.h>
#include <LibFileSystem/FileSystem.h>
#include <LibWebView/Application.h>
#include <LibWebView/ExtensionNetRequest.h>
#include <LibWebView/Extensions.h>
#include <LibWebView/Utilities.h>

namespace WebView {

using namespace Web::Extensions::NetRequest;

// Chrome guarantees an extension 30000 static rules and shares a pool of 300000 more among all.
static constexpr size_t maximum_static_rules = guaranteed_minimum_static_rules + 300000;
static constexpr size_t maximum_static_regex_rules_per_ruleset = 1000;
static constexpr auto match_lifetime = AK::Duration::from_seconds(300);

static bool may_use_api(InstalledExtension const& extension)
{
    return extension.enabled && (extension.manifest.has_permission("declarativeNetRequest"sv) || extension.manifest.has_permission("declarativeNetRequestWithHostAccess"sv));
}

NonnullOwnPtr<ExtensionNetRequest> ExtensionNetRequest::create(ByteString storage_directory)
{
    return adopt_own(*new ExtensionNetRequest(move(storage_directory)));
}

ExtensionNetRequest::ExtensionNetRequest(ByteString storage_directory)
    : m_storage_directory(move(storage_directory))
{
}

ExtensionNetRequest::~ExtensionNetRequest()
{
    if (m_action_count_timer)
        m_action_count_timer->stop();
    if (m_release_timer)
        m_release_timer->stop();
}

bool ExtensionNetRequest::has_saved_state(StringView extension_id) const
{
    return !m_storage_directory.is_empty() && FileSystem::exists(file_for(extension_id));
}

ByteString ExtensionNetRequest::file_for(StringView extension_id) const
{
    return LexicalPath::join(m_storage_directory, ByteString::formatted("{}.declarativeNetRequest.json", extension_id)).string();
}

static Vector<i32> ids_of(Optional<JsonArray const&> array)
{
    Vector<i32> ids;
    if (!array.has_value())
        return ids;
    for (auto const& value : array->values()) {
        if (auto id = value.get_i32(); id.has_value())
            ids.append(*id);
    }
    return ids;
}

ExtensionNetRequest::State& ExtensionNetRequest::state(String const& extension_id)
{
    auto& state = m_states.ensure(extension_id);
    if (state.loaded)
        return state;
    state.loaded = true;
    if (m_storage_directory.is_empty())
        return state;
    auto file = Core::File::open(file_for(extension_id), Core::File::OpenMode::Read);
    if (file.is_error())
        return state;
    auto contents = file.value()->read_until_eof();
    if (contents.is_error())
        return state;
    auto json = JsonValue::from_string(StringView { contents.value().bytes() });
    if (json.is_error() || !json.value().is_object())
        return state;
    auto const& object = json.value().as_object();
    if (auto enabled = object.get_array("enabledRulesets"sv); enabled.has_value()) {
        Vector<String> ids;
        for (auto const& value : enabled->values()) {
            if (value.is_string())
                ids.append(value.as_string());
        }
        state.enabled_rulesets = move(ids);
    }
    if (auto disabled = object.get_object("disabledRules"sv); disabled.has_value()) {
        disabled->for_each_member([&](String const& ruleset, JsonValue const& ids) {
            if (ids.is_array())
                state.disabled_static_rules.set(ruleset, ids_of(ids.as_array()));
        });
    }
    if (auto rules = object.get_array("dynamicRules"sv); rules.has_value()) {
        for (auto const& value : rules->values()) {
            if (auto rule = parse_rule(value); !rule.is_error())
                state.dynamic_rules.append({ value, rule.release_value() });
        }
    }
    state.count_as_badge = object.get_bool("countAsBadge"sv).value_or(false);
    return state;
}

ErrorOr<void> ExtensionNetRequest::save(String const& extension_id, State const& state) const
{
    if (m_storage_directory.is_empty())
        return {};
    JsonObject object;
    if (state.enabled_rulesets.has_value()) {
        JsonArray ids;
        for (auto const& id : *state.enabled_rulesets)
            ids.must_append(id);
        object.set("enabledRulesets"sv, move(ids));
    }
    JsonObject disabled;
    for (auto const& [ruleset, ids] : state.disabled_static_rules) {
        JsonArray list;
        for (auto id : ids)
            list.must_append(id);
        disabled.set(ruleset, move(list));
    }
    object.set("disabledRules"sv, move(disabled));
    JsonArray rules;
    for (auto const& stored : state.dynamic_rules)
        rules.must_append(stored.json);
    object.set("dynamicRules"sv, move(rules));
    object.set("countAsBadge"sv, state.count_as_badge);
    return write_json_file(file_for(extension_id), object);
}

void ExtensionNetRequest::forget_extension(StringView extension_id)
{
    auto id = MUST(String::from_utf8(extension_id));
    m_states.remove(id);
    m_matches.remove(id);
    m_action_counts.remove(id);
    m_static_rules.remove_all_matching([&](auto const& key, auto const&) { return key.starts_with_bytes(ByteString::formatted("{}\n", extension_id)); });
    if (!m_storage_directory.is_empty())
        (void)FileSystem::remove(file_for(extension_id), FileSystem::RecursionMode::Disallowed);
    rules_did_change();
}

Vector<String> ExtensionNetRequest::enabled_rulesets(String const& extension_id, State& state) const
{
    Vector<String> ids;
    auto extension = Application::extension_store().find(extension_id);
    if (!extension.has_value())
        return ids;
    for (auto const& resource : extension->manifest.rule_resources) {
        bool enabled = state.enabled_rulesets.has_value() ? state.enabled_rulesets->contains_slow(resource.id) : resource.enabled;
        if (enabled)
            ids.append(resource.id);
    }
    return ids;
}

// A static rule that Chrome would refuse is left out, as Chrome does, and the rest of its ruleset still applies.
Vector<Rule> const& ExtensionNetRequest::static_rules(String const& extension_id, StringView ruleset_id)
{
    auto key = MUST(String::formatted("{}\n{}", extension_id, ruleset_id));
    if (auto existing = m_static_rules.find(key); existing != m_static_rules.end())
        return existing->value;
    Vector<Rule> rules;
    auto& store = Application::extension_store();
    auto extension = store.find(extension_id);
    Optional<String> path;
    if (extension.has_value()) {
        for (auto const& resource : extension->manifest.rule_resources) {
            if (resource.id == ruleset_id)
                path = resource.path;
        }
    }
    if (path.has_value()) {
        if (auto contents = store.read_file(extension_id, *path); !contents.is_error()) {
            if (auto json = JsonValue::from_string(StringView { contents.value().bytes() }); !json.is_error() && json.value().is_array()) {
                size_t regex_rules = 0;
                for (auto const& value : json.value().as_array().values()) {
                    auto rule = parse_rule(value);
                    if (rule.is_error() || rule.value().only_for_some_tabs)
                        continue;
                    if (rule.value().regex_filter.has_value() && ++regex_rules > maximum_static_regex_rules_per_ruleset)
                        continue;
                    rules.append(rule.release_value());
                }
            }
        }
    }
    release_static_rules_later();
    return m_static_rules.set(key, move(rules)), m_static_rules.find(key)->value;
}

static ErrorOr<Vector<i32>, String> rule_ids(JsonObject const& object, StringView key)
{
    auto value = object.get(key);
    if (!value.has_value())
        return Vector<i32> {};
    if (!value->is_array())
        return MUST(String::formatted("\"{}\" must be a list of rule ids.", key));
    return ids_of(value->as_array());
}

ErrorOr<void, String> ExtensionNetRequest::update_rules(String const& extension_id, JsonValue const& argument, bool session)
{
    if (!argument.is_object())
        return "The options must be an object."_string;
    auto const& options = argument.as_object();
    auto& current_state = state(extension_id);
    auto rules = session ? current_state.session_rules : current_state.dynamic_rules;
    HashTable<i32> removed;
    for (auto id : TRY(rule_ids(options, "removeRuleIds"sv)))
        removed.set(id);
    rules.remove_all_matching([&](StoredRule const& stored) { return removed.contains(stored.rule.id); });
    HashTable<i32> ids;
    for (auto const& stored : rules)
        ids.set(stored.rule.id);

    if (auto added = options.get("addRules"sv); added.has_value()) {
        if (!added->is_array())
            return "\"addRules\" must be a list of rules."_string;
        for (auto const& value : added->as_array().values()) {
            auto rule = TRY(parse_rule(value));
            if (rule.only_for_some_tabs && !session)
                return MUST(String::formatted("Rule with id {} specifies \"tabIds\", which only session rules may.", rule.id));
            if (ids.set(rule.id) != HashSetResult::InsertedNewEntry)
                return MUST(String::formatted("Rule with id {} does not have a unique ID.", rule.id));
            rules.append({ value, move(rule) });
        }
    }

    auto unsafe = 0uz;
    for (auto const& stored : rules)
        unsafe += stored.rule.is_safe() ? 0 : 1;
    if (rules.size() > (session ? maximum_session_rules : maximum_dynamic_rules) || unsafe > (session ? maximum_unsafe_session_rules : maximum_unsafe_dynamic_rules))
        return session ? "Session rule count exceeded."_string : "Dynamic rule count exceeded."_string;
    auto const& other = session ? current_state.dynamic_rules : current_state.session_rules;
    auto regex_count = 0uz;
    for (auto const& stored : rules)
        regex_count += stored.rule.regex_filter.has_value() ? 1 : 0;
    for (auto const& stored : other)
        regex_count += stored.rule.regex_filter.has_value() ? 1 : 0;
    if (regex_count > maximum_regex_rules)
        return "Regex rule count exceeded."_string;

    (session ? current_state.session_rules : current_state.dynamic_rules) = move(rules);
    if (!session)
        (void)save(extension_id, current_state);
    rules_did_change();
    return {};
}

static ErrorOr<Vector<String>, String> ruleset_ids(JsonObject const& object, StringView key, InstalledExtension const& extension)
{
    Vector<String> ids;
    auto value = object.get(key);
    if (!value.has_value())
        return ids;
    if (!value->is_array())
        return MUST(String::formatted("\"{}\" must be a list of ruleset ids.", key));
    for (auto const& id : value->as_array().values()) {
        if (!id.is_string() || !any_of(extension.manifest.rule_resources, [&](auto const& resource) { return resource.id == id.as_string(); }))
            return MUST(String::formatted("Invalid ruleset id: {}.", id.is_string() ? id.as_string() : "?"_string));
        ids.append(id.as_string());
    }
    return ids;
}

ErrorOr<void, String> ExtensionNetRequest::update_enabled_rulesets(String const& extension_id, JsonValue const& argument)
{
    auto extension = Application::extension_store().find(extension_id);
    if (!extension.has_value() || !argument.is_object())
        return "The options must be an object."_string;
    auto disable = TRY(ruleset_ids(argument.as_object(), "disableRulesetIds"sv, *extension));
    auto enable = TRY(ruleset_ids(argument.as_object(), "enableRulesetIds"sv, *extension));
    auto& current_state = state(extension_id);
    auto enabled = enabled_rulesets(extension_id, current_state);
    enabled.remove_all_matching([&](auto const& id) { return disable.contains_slow(id); });
    for (auto const& id : enable) {
        if (!enabled.contains_slow(id))
            enabled.append(id);
    }
    if (enabled.size() > maximum_enabled_static_rulesets)
        return "The number of enabled static rulesets exceeds the limit."_string;
    size_t rule_count = 0;
    for (auto const& id : enabled)
        rule_count += static_rules(extension_id, id).size();
    if (rule_count > maximum_static_rules)
        return "The number of enabled static rules exceeds the rule count limit."_string;
    current_state.enabled_rulesets = move(enabled);
    (void)save(extension_id, current_state);
    rules_did_change();
    return {};
}

void ExtensionNetRequest::extensions_did_change()
{
    auto& store = Application::extension_store();
    // NB: An update may bring other rulesets, which are read again.
    m_static_rules.clear();
    m_states.remove_all_matching([&](auto const& id, auto const&) { return !store.find(id).has_value(); });
    rules_did_change();
}

void ExtensionNetRequest::rules_did_change()
{
    rebuild();
}

void ExtensionNetRequest::rebuild()
{
    auto& store = Application::extension_store();
    Vector<InstalledExtension const*> extensions;
    for (auto const& extension : store.extensions()) {
        if (may_use_api(extension))
            extensions.append(&extension);
    }
    quick_sort(extensions, [](auto const* a, auto const* b) { return a->installed_at > b->installed_at; });

    bool wants_matches = false;
    for (auto const* extension : extensions)
        wants_matches |= extension->manifest.has_permission("declarativeNetRequestFeedback"sv) || extension->manifest.has_permission("activeTab"sv) || state(extension->id).count_as_badge;
    m_wants_matches = wants_matches;
    m_rules = {};

    auto key = cache_key(extensions);
    if (key.has_value()) {
        if (auto cached = read_cache(*key); cached.has_value()) {
            m_rules = cached.release_value();
            if (on_rules_changed)
                on_rules_changed();
            return;
        }
    }

    Vector<ExtensionRuleSources> sources;
    size_t rule_count = 0;
    for (auto const* extension : extensions) {
        auto& extension_state = state(extension->id);
        ExtensionRuleSources entry;
        entry.extension_id = extension->id;
        entry.needs_host_access_for_all_actions = !extension->manifest.has_permission("declarativeNetRequest"sv);
        entry.host_permissions = extension->manifest.host_permissions;
        for (auto const& ruleset : enabled_rulesets(extension->id, extension_state)) {
            auto rules = static_rules(extension->id, ruleset);
            if (auto disabled = extension_state.disabled_static_rules.get(ruleset); disabled.has_value() && !disabled->is_empty()) {
                HashTable<i32> off;
                for (auto id : *disabled)
                    off.set(id);
                rules.remove_all_matching([&](Rule const& rule) { return off.contains(rule.id); });
            }
            rule_count += rules.size();
            entry.sources.append({ ruleset, move(rules) });
        }
        auto add_stored = [&](StringView ruleset, Vector<StoredRule> const& list) {
            Vector<Rule> rules;
            for (auto const& stored : list)
                rules.append(stored.rule);
            rule_count += rules.size();
            entry.sources.append({ MUST(String::from_utf8(ruleset)), move(rules) });
        };
        add_stored(dynamic_ruleset_id, extension_state.dynamic_rules);
        add_stored(session_ruleset_id, extension_state.session_rules);
        sources.append(move(entry));
    }

    ByteBuffer compiled;
    if (rule_count != 0) {
        if (auto result = compile_rules(sources); !result.is_error())
            compiled = result.release_value();
    }
    if (!compiled.is_empty()) {
        if (auto buffer = Core::AnonymousBuffer::create_with_size(compiled.size()); !buffer.is_error()) {
            memcpy(buffer.value().data<u8>(), compiled.data(), compiled.size());
            m_rules = buffer.release_value();
        }
    }
    if (key.has_value())
        write_cache(*key, compiled.bytes());
    release_static_rules_later();
    if (on_rules_changed)
        on_rules_changed();
}

void ExtensionNetRequest::did_match_rules(Optional<u64> tab_id, Vector<MatchedRule> const& rules)
{
    auto now = UnixDateTime::now();
    for (auto const& matched : rules) {
        auto extension = Application::extension_store().find(matched.extension_id);
        if (!extension.has_value() || !may_use_api(*extension))
            continue;
        auto& matches = m_matches.ensure(matched.extension_id);
        matches.remove_all_matching([&](Match const& match) { return now - match.time > match_lifetime; });
        if (matches.size() < 10000)
            matches.append({ matched.rule_id, matched.ruleset_id, tab_id, now });
        if (tab_id.has_value() && matched.action != ActionType::Allow && matched.action != ActionType::AllowAllRequests && matched.action != ActionType::ModifyHeaders && state(matched.extension_id).count_as_badge) {
            ++m_action_counts.ensure(matched.extension_id).ensure(*tab_id);
            action_counts_did_change();
        }
    }
}

void ExtensionNetRequest::release_static_rules_later()
{
    if (!m_release_timer)
        m_release_timer = Core::Timer::create_single_shot(AK::Duration::from_seconds(60), [this] { m_static_rules.clear(); });
    m_release_timer->restart();
}

void ExtensionNetRequest::action_counts_did_change()
{
    if (!m_action_count_timer) {
        m_action_count_timer = Core::Timer::create_single_shot(AK::Duration::from_milliseconds(250), [this] {
            if (on_action_count_changed)
                on_action_count_changed({});
        });
    }
    if (!m_action_count_timer->is_active())
        m_action_count_timer->start();
}

void ExtensionNetRequest::tab_did_navigate(u64 tab_id)
{
    for (auto& entry : m_action_counts) {
        if (entry.value.remove(tab_id))
            action_counts_did_change();
    }
}

void ExtensionNetRequest::for_each_action_count(StringView extension_id, Function<void(u64, u32)> const& callback) const
{
    auto id = MUST(String::from_utf8(extension_id));
    auto state = m_states.get(id);
    if (!state.has_value() || !state->count_as_badge)
        return;
    if (auto counts = m_action_counts.get(id); counts.has_value()) {
        for (auto const& [tab, count] : *counts)
            callback(tab, count);
    }
}

Optional<u32> ExtensionNetRequest::action_count(StringView extension_id, u64 tab_id) const
{
    auto id = MUST(String::from_utf8(extension_id));
    auto state = m_states.get(id);
    if (!state.has_value() || !state->count_as_badge)
        return {};
    auto counts = m_action_counts.get(id);
    if (!counts.has_value())
        return 0u;
    return counts->get(tab_id).value_or(0);
}

}
