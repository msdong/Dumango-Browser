/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/HashMap.h>
#include <AK/QuickSort.h>
#include <AK/StringBuilder.h>
#include <LibWebCommon/Extensions/NetRequestFormat.h>
#include <LibWebCommon/Extensions/NetRequestCompile.h>
#include <LibWebCommon/Extensions/NetRequestUrlFilter.h>

namespace Web::Extensions::NetRequest {

namespace {

class Writer {
public:
    Writer()
    {
        m_words.resize(Format::HeaderWords);
    }

    u32 string(StringView text)
    {
        if (auto existing = m_string_offsets.get(text); existing.has_value())
            return *existing;
        auto offset = static_cast<u32>(m_strings.size());
        u32 length = text.length();
        m_strings.append(reinterpret_cast<u8 const*>(&length), sizeof(length));
        m_strings.append(text.bytes());
        m_string_offsets.set(MUST(String::from_utf8(text)), offset);
        return offset;
    }

    u32 optional_string(Optional<String> const& text)
    {
        return text.has_value() ? string(*text) : Format::no_string;
    }

    // Long lists of domains recur across rules, so each is written once.
    u32 list(Vector<String> const& entries)
    {
        if (entries.is_empty())
            return 0;
        StringBuilder key;
        for (auto const& entry : entries)
            key.appendff("{}\n", entry);
        auto key_string = MUST(key.to_string());
        if (auto existing = m_lists.get(key_string); existing.has_value())
            return *existing;
        auto at = static_cast<u32>(m_words.size());
        m_words.append(entries.size());
        for (auto const& entry : entries)
            m_words.append(string(entry));
        m_lists.set(move(key_string), at);
        return at;
    }

    Vector<u32>& words() { return m_words; }

    ErrorOr<ByteBuffer> finish()
    {
        m_words[Format::WordCount] = m_words.size();
        m_words[Format::StringsSize] = m_strings.size();
        auto words_size = m_words.size() * sizeof(u32);
        auto buffer = TRY(ByteBuffer::create_uninitialized(words_size + m_strings.size()));
        memcpy(buffer.data(), m_words.data(), words_size);
        if (!m_strings.is_empty())
            memcpy(buffer.data() + words_size, m_strings.data(), m_strings.size());
        return buffer;
    }

private:
    Vector<u32> m_words;
    ByteBuffer m_strings;
    HashMap<String, u32> m_string_offsets;
    HashMap<String, u32> m_lists;
};

struct PendingRule {
    Rule const* rule;
    u32 extension;
    u32 ruleset;
};

}

ErrorOr<ByteBuffer> compile_rules(ReadonlySpan<ExtensionRuleSources> extensions)
{
    Writer writer;
    Vector<PendingRule> pending;
    Vector<u32> extension_records;
    for (size_t index = 0; index < extensions.size(); ++index) {
        auto const& extension = extensions[index];
        extension_records.append(writer.string(extension.extension_id));
        extension_records.append(extension.needs_host_access_for_all_actions ? Format::needs_host_access_for_all_actions : 0);
        extension_records.append(writer.list(extension.host_permissions));
        for (auto const& source : extension.sources) {
            auto ruleset = writer.string(source.ruleset_id);
            for (auto const& rule : source.rules) {
                if (!rule.only_for_some_tabs)
                    pending.append({ &rule, static_cast<u32>(index), ruleset });
            }
        }
    }

    auto& words = writer.words();
    words[Format::ExtensionCount] = extensions.size();
    words[Format::ExtensionsAt] = words.size();
    words.extend(extension_records);

    struct IndexEntry {
        u32 hash;
        u32 rule;
    };
    Vector<IndexEntry> index;
    Vector<u32> fallback;
    Vector<u32> response_rules;
    u32 regex_count = 0;
    u32 allow_all_requests_count = 0;
    Vector<u32> records;
    records.ensure_capacity(pending.size() * Format::RuleWords);
    for (u32 number = 0; number < pending.size(); ++number) {
        auto const& rule = *pending[number].rule;
        u32 flags = to_underlying(rule.action) | (to_underlying(rule.domain_type) << Format::domain_type_shift) | (pending[number].extension << Format::extension_shift);
        if (rule.is_case_sensitive)
            flags |= Format::case_sensitive;
        if (rule.redirects_to_extension)
            flags |= Format::redirects_to_extension;
        if (rule.action == ActionType::AllowAllRequests)
            ++allow_all_requests_count;

        u32 filter = Format::no_string;
        u32 regex_literal = Format::no_string;
        u32 regex_index = 0;
        Optional<u32> token;
        if (rule.regex_filter.has_value()) {
            flags |= Format::is_regex;
            filter = writer.string(*rule.regex_filter);
            regex_literal = writer.optional_string(regex_required_literal(*rule.regex_filter));
            regex_index = regex_count++;
        } else if (rule.url_filter.has_value()) {
            auto lowered = rule.is_case_sensitive ? *rule.url_filter : rule.url_filter->to_ascii_lowercase();
            auto parsed = parse_url_filter(lowered);
            flags |= to_underlying(parsed.left) << Format::left_anchor_shift;
            if (parsed.right_anchored)
                flags |= Format::right_anchored;
            filter = writer.string(parsed.body);
            auto lowered_body = rule.is_case_sensitive ? MUST(String::from_utf8(parsed.body)).to_ascii_lowercase() : MUST(String::from_utf8(parsed.body));
            auto lowered_filter = ParsedUrlFilter { parsed.left, parsed.right_anchored, lowered_body };
            if (auto word = indexing_token(lowered_filter); word.has_value())
                token = token_hash(*word);
        }

        if (rule.response_header_condition_json.has_value()) {
            flags |= Format::needs_response_headers;
            response_rules.append(number);
        } else if (token.has_value()) {
            index.append({ *token, number });
        } else {
            fallback.append(number);
        }

        records.append(static_cast<u32>(rule.id));
        records.append(static_cast<u32>(rule.priority));
        records.append(flags);
        records.append(rule.effective_resource_types());
        records.append(rule.request_methods | (static_cast<u32>(rule.excluded_request_methods) << 16));
        records.append(filter);
        records.append(writer.list(rule.initiator_domains));
        records.append(writer.list(rule.excluded_initiator_domains));
        records.append(writer.list(rule.request_domains));
        records.append(writer.list(rule.excluded_request_domains));
        records.append(writer.optional_string(rule.action_json));
        records.append(pending[number].ruleset);
        records.append(writer.optional_string(rule.response_header_condition_json));
        records.append(regex_literal);
        records.append(regex_index);
    }
    static_assert(Format::RuleWords == 15);

    words[Format::RuleCount] = pending.size();
    words[Format::RulesAt] = words.size();
    words.extend(records);

    quick_sort(index, [](auto const& a, auto const& b) { return a.hash < b.hash || (a.hash == b.hash && a.rule < b.rule); });
    words[Format::IndexCount] = index.size();
    words[Format::IndexAt] = words.size();
    for (auto const& entry : index) {
        words.append(entry.hash);
        words.append(entry.rule);
    }
    words[Format::FallbackCount] = fallback.size();
    words[Format::FallbackAt] = words.size();
    words.extend(fallback);
    words[Format::ResponseRuleCount] = response_rules.size();
    words[Format::ResponseRulesAt] = words.size();
    words.extend(response_rules);
    words[Format::AllowAllRequestsCount] = allow_all_requests_count;
    words[Format::RegexCount] = regex_count;
    words[Format::Magic] = Format::magic;
    return writer.finish();
}

}
