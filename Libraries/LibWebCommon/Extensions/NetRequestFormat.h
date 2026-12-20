/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/String.h>
#include <AK/StringView.h>
#include <AK/Types.h>
#include <LibURL/URL.h>
#include <LibWebCommon/Extensions/NetRequestRule.h>
#include <LibWebCommon/Extensions/NetRequestUrlFilter.h>

// The layout of compiled rules: 32-bit words, then the strings. A string is referred to by its offset among the strings,
// where its length comes first; a list by the index of its first word, its length.
namespace Web::Extensions::NetRequest::Format {

static constexpr u32 magic = 0x31524E44; // "DNR1"
static constexpr u32 no_string = 0xFFFFFFFF;

enum Header : u32 {
    Magic,
    RuleCount,
    RulesAt,
    IndexCount,
    IndexAt,
    FallbackCount,
    FallbackAt,
    ExtensionCount,
    ExtensionsAt,
    ResponseRuleCount,
    ResponseRulesAt,
    AllowAllRequestsCount,
    RegexCount,
    WordCount,
    StringsSize,
    HeaderWords,
};

enum RuleField : u32 {
    Id,
    Priority,
    Flags,
    ResourceTypes,
    Methods,
    Filter,
    InitiatorDomains,
    ExcludedInitiatorDomains,
    RequestDomains,
    ExcludedRequestDomains,
    Action,
    Ruleset,
    ResponseHeaderCondition,
    RegexLiteral,
    RegexIndex,
    RuleWords,
};

// Flags of a rule.
static constexpr u32 action_mask = 0x7;
static constexpr u32 domain_type_shift = 3;
static constexpr u32 case_sensitive = 1u << 5;
static constexpr u32 is_regex = 1u << 6;
static constexpr u32 left_anchor_shift = 7;
static constexpr u32 right_anchored = 1u << 9;
static constexpr u32 only_for_some_tabs = 1u << 10;
static constexpr u32 needs_response_headers = 1u << 11;
static constexpr u32 redirects_to_extension = 1u << 12;
static constexpr u32 extension_shift = 16;

enum ExtensionField : u32 {
    ExtensionId,
    ExtensionFlags,
    HostPermissions,
    ExtensionWords,
};
static constexpr u32 needs_host_access_for_all_actions = 1;


struct Context {
    URL::URL url;
    String serialized;
    String lower;
    HostSpan host;
    String request_host;
    Optional<String> initiator_host;
    bool third_party { false };
    ResourceType type;
    RequestMethod method;
};

// Reads the compiled rules, with every offset checked, so that rules that do not fit their buffer match nothing.
struct View {
    ReadonlyBytes bytes;

    u32 word_count() const { return bytes.size() / sizeof(u32); }
    u32 word(u32 index) const
    {
        if (index >= word_count())
            return 0;
        u32 value;
        memcpy(&value, bytes.data() + index * sizeof(u32), sizeof(u32));
        return value;
    }
    u32 header(Header field) const { return word(field); }
    u32 rule_field(u32 rule, RuleField field) const { return word(header(RulesAt) + rule * RuleWords + field); }
    u32 extension_field(u32 extension, ExtensionField field) const { return word(header(ExtensionsAt) + extension * ExtensionWords + field); }

    StringView string(u32 offset) const
    {
        auto strings_at = static_cast<size_t>(header(WordCount)) * sizeof(u32);
        auto strings_size = static_cast<size_t>(header(StringsSize));
        if (offset == no_string || static_cast<size_t>(offset) + sizeof(u32) > strings_size)
            return {};
        u32 length;
        memcpy(&length, bytes.data() + strings_at + offset, sizeof(u32));
        if (static_cast<size_t>(offset) + sizeof(u32) + length > strings_size)
            return {};
        return { reinterpret_cast<char const*>(bytes.data() + strings_at + offset + sizeof(u32)), length };
    }

    // Whether the host, or a domain it belongs to, is in a sorted list.
    bool list_holds_domain(u32 list, StringView host) const
    {
        auto count = word(list);
        if (count == 0 || static_cast<size_t>(list) + count >= word_count())
            return false;
        auto holds = [&](StringView domain) {
            size_t low = 0;
            size_t high = count;
            while (low < high) {
                auto middle = (low + high) / 2;
                auto entry = string(word(list + 1 + middle));
                if (entry == domain)
                    return true;
                if (entry < domain)
                    low = middle + 1;
                else
                    high = middle;
            }
            return false;
        };
        while (!host.is_empty()) {
            if (holds(host))
                return true;
            auto dot = host.find('.');
            if (!dot.has_value())
                break;
            host = host.substring_view(*dot + 1);
        }
        return false;
    }
};

}
