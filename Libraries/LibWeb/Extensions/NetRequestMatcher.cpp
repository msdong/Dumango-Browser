/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/HashTable.h>
#include <AK/BinarySearch.h>
#include <AK/QuickSort.h>
#include <AK/Utf16String.h>
#include <LibHTTP/HeaderList.h>
#include <LibRegex/ECMAScriptRegex.h>
#include <LibWebCommon/Extensions/NetRequestFormat.h>
#include <LibWeb/Extensions/NetRequestIndex.h>
#include <LibWebCommon/Extensions/NetRequestUrlFilter.h>
#include <LibWebCommon/Extensions/MatchPattern.h>

namespace Web::Extensions::NetRequest {

namespace F = Format;
using Format::Context;
using Format::View;

static Atomic<bool> s_report_matches { false };

void set_report_matches(bool report)
{
    s_report_matches.store(report, AK::MemoryOrder::memory_order_relaxed);
}

bool report_matches()
{
    return s_report_matches.load(AK::MemoryOrder::memory_order_relaxed);
}

static Mutex s_current_mutex;
static RefPtr<Matcher> s_current;

void Matcher::set_current(RefPtr<Matcher> matcher)
{
    MutexLocker locker(s_current_mutex);
    s_current = move(matcher);
}

RefPtr<Matcher> Matcher::current()
{
    MutexLocker locker(s_current_mutex);
    return s_current;
}

Matcher::Matcher(Core::ImmutableSharedBuffer buffer)
    : m_buffer(move(buffer))
    , m_bytes(m_buffer.bytes())
{
}

Matcher::~Matcher() = default;

ErrorOr<NonnullRefPtr<Matcher>> Matcher::create(Core::ImmutableSharedBuffer buffer)
{
    auto matcher = adopt_ref(*new Matcher(move(buffer)));
    TRY(matcher->validate());
    View view { matcher->m_bytes };
    matcher->m_regexes.resize(view.header(F::RegexCount));
    for (u32 rule = 0; rule < view.header(F::RuleCount); ++rule) {
        auto flags = view.rule_field(rule, F::Flags);
        auto index = view.rule_field(rule, F::RegexIndex);
        if (!(flags & F::is_regex) || index >= matcher->m_regexes.size())
            continue;
        auto pattern = Utf16String::from_utf8_without_validation(view.string(view.rule_field(rule, F::Filter)));
        regex::ECMAScriptCompileFlags compile_flags;
        compile_flags.ignore_case = !(flags & F::case_sensitive);
        if (auto compiled = regex::ECMAScriptRegex::compile(pattern.utf16_view(), compile_flags); !compiled.is_error())
            matcher->m_regexes[index] = make<regex::ECMAScriptRegex>(compiled.release_value());
    }
    return matcher;
}

ErrorOr<void> Matcher::validate()
{
    View view { m_bytes };
    if (m_bytes.size() < F::HeaderWords * sizeof(u32) || view.header(F::Magic) != F::magic)
        return Error::from_string_literal("The rules are not in the expected form");
    auto words = static_cast<size_t>(view.header(F::WordCount));
    if (words * sizeof(u32) + view.header(F::StringsSize) != m_bytes.size())
        return Error::from_string_literal("The rules are cut short");
    auto fits = [&](F::Header at, F::Header count, size_t width) {
        return static_cast<size_t>(view.header(at)) + static_cast<size_t>(view.header(count)) * width <= words;
    };
    if (!fits(F::RulesAt, F::RuleCount, F::RuleWords) || !fits(F::IndexAt, F::IndexCount, 2) || !fits(F::FallbackAt, F::FallbackCount, 1)
        || !fits(F::ExtensionsAt, F::ExtensionCount, F::ExtensionWords) || !fits(F::ResponseRulesAt, F::ResponseRuleCount, 1))
        return Error::from_string_literal("The rules do not fit their buffer");
    return {};
}

size_t Matcher::rule_count() const
{
    return View { m_bytes }.header(F::RuleCount);
}

bool Matcher::has_response_header_rules() const
{
    return View { m_bytes }.header(F::ResponseRuleCount) != 0;
}

void Matcher::for_each_candidate(Context const& context, Function<void(u32)> const& callback) const
{
    View view { m_bytes };
    auto rule_count = view.header(F::RuleCount);
    auto index_at = view.header(F::IndexAt);
    auto index_count = view.header(F::IndexCount);
    // NB: A URL has a few dozen words; a long one checks the ones it has seen in a hash table instead of a list.
    Vector<u32, 32> seen;
    HashTable<u32> seen_many;
    for_each_token(context.lower, [&](StringView token) {
        auto hash = token_hash(token);
        if (seen.size() < 32) {
            if (seen.contains_slow(hash))
                return;
            seen.append(hash);
        } else if (seen.contains_slow(hash) || seen_many.set(hash) != HashSetResult::InsertedNewEntry) {
            return;
        }
        size_t low = 0;
        size_t high = index_count;
        while (low < high) {
            auto middle = (low + high) / 2;
            if (view.word(index_at + middle * 2) < hash)
                low = middle + 1;
            else
                high = middle;
        }
        for (auto at = low; at < index_count && view.word(index_at + at * 2) == hash; ++at) {
            auto rule = view.word(index_at + at * 2 + 1);
            if (rule < rule_count)
                callback(rule);
        }
    });
    auto fallback_at = view.header(F::FallbackAt);
    for (u32 i = 0; i < view.header(F::FallbackCount); ++i) {
        auto rule = view.word(fallback_at + i);
        if (rule < rule_count)
            callback(rule);
    }
}

bool Matcher::regex_matches(u32 regex_index, StringView url, bool) const
{
    if (regex_index >= m_regexes.size() || !m_regexes[regex_index])
        return false;
    auto input = Utf16String::from_utf8_without_validation(url);
    MutexLocker locker(m_regex_mutex);
    return m_regexes[regex_index]->test(input.utf16_view(), 0) == regex::MatchResult::Match;
}

bool Matcher::rule_matches(u32 rule, Context const& context) const
{
    View view { m_bytes };
    auto flags = view.rule_field(rule, F::Flags);
    if (flags & F::only_for_some_tabs)
        return false;
    if (!(view.rule_field(rule, F::ResourceTypes) & bit(context.type)))
        return false;
    auto methods = view.rule_field(rule, F::Methods);
    auto method_bit = 1u << to_underlying(context.method);
    if (((methods & 0xFFFF) != 0 && !(methods & method_bit)) || ((methods >> 16) & method_bit))
        return false;

    auto filter = view.string(view.rule_field(rule, F::Filter));
    bool case_sensitive = flags & F::case_sensitive;
    if (flags & F::is_regex) {
        auto literal = view.string(view.rule_field(rule, F::RegexLiteral));
        if (!literal.is_empty() && !context.lower.bytes_as_string_view().contains(literal))
            return false;
        if (!regex_matches(view.rule_field(rule, F::RegexIndex), context.serialized, case_sensitive))
            return false;
    } else if (view.rule_field(rule, F::Filter) != F::no_string) {
        ParsedUrlFilter parsed { static_cast<LeftAnchor>((flags >> F::left_anchor_shift) & 0x3), (flags & F::right_anchored) != 0, filter };
        auto url = case_sensitive ? context.serialized.bytes_as_string_view() : context.lower.bytes_as_string_view();
        if (!url_filter_matches(parsed, url, context.host))
            return false;
    }

    auto domain_type = static_cast<DomainType>((flags >> F::domain_type_shift) & 0x3);
    if ((domain_type == DomainType::FirstParty && context.third_party) || (domain_type == DomainType::ThirdParty && !context.third_party))
        return false;
    if (auto list = view.rule_field(rule, F::RequestDomains); list != 0 && !view.list_holds_domain(list, context.request_host))
        return false;
    if (auto list = view.rule_field(rule, F::ExcludedRequestDomains); list != 0 && view.list_holds_domain(list, context.request_host))
        return false;
    if (auto list = view.rule_field(rule, F::InitiatorDomains); list != 0 && (!context.initiator_host.has_value() || !view.list_holds_domain(list, *context.initiator_host)))
        return false;
    if (auto list = view.rule_field(rule, F::ExcludedInitiatorDomains); list != 0 && context.initiator_host.has_value() && view.list_holds_domain(list, *context.initiator_host))
        return false;
    return true;
}

Optional<Vector<String>> Matcher::regex_captures(u32 regex_index, StringView url) const
{
    if (regex_index >= m_regexes.size() || !m_regexes[regex_index])
        return {};
    auto input = Utf16String::from_utf8_without_validation(url);
    auto view = input.utf16_view();
    MutexLocker locker(m_regex_mutex);
    auto const& regex = *m_regexes[regex_index];
    if (regex.exec(view, 0) != regex::MatchResult::Match)
        return {};
    Vector<String> captures;
    for (unsigned group = 0; group < regex.total_groups() && group < 10; ++group) {
        auto start = regex.capture_slot(group * 2);
        auto end = regex.capture_slot(group * 2 + 1);
        if (start < 0 || end < start)
            captures.append({});
        else
            captures.append(MUST(view.substring_view(start, end - start).to_utf8()));
    }
    return captures;
}

}
