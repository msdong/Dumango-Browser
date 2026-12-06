/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/StringBuilder.h>
#include <LibCore/Environment.h>
#include <LibCrypto/Hash/Hash.h>
#include <LibURL/Parser.h>
#include <LibWebView/BrowserFetch.h>
#include <LibWebView/PasswordLeakCheck.h>

namespace WebView {

// A few requests run at once, so that a long list is done quickly without flooding the service.
static constexpr size_t maximum_requests_in_flight = 4;
// A range answer is some tens of kilobytes; this leaves room for the padding.
static constexpr size_t maximum_response_size = 2 * MiB;

String PasswordLeakCheck::hash_of(StringView password)
{
    auto digest = Crypto::Hash::digest(Crypto::Hash::HashKind::SHA1, password.bytes());
    StringBuilder builder;
    for (auto byte : digest.bytes())
        builder.appendff("{:02X}", byte);
    return MUST(builder.to_string());
}

u64 PasswordLeakCheck::count_in_range_response(StringView hash_suffix, StringView response)
{
    u64 count = 0;
    response.for_each_split_view('\n', SplitBehavior::Nothing, [&](StringView line) {
        line = line.trim_whitespace();
        auto colon = line.find(':');
        if (!colon.has_value())
            return;
        auto suffix = line.substring_view(0, *colon);
        if (!suffix.equals_ignoring_ascii_case(hash_suffix))
            return;
        if (auto value = line.substring_view(*colon + 1).to_number<u64>(); value.has_value())
            count = *value;
    });
    return count;
}

PasswordLeakCheck& PasswordLeakCheck::the()
{
    static PasswordLeakCheck check;
    return check;
}

void PasswordLeakCheck::forget()
{
    ++m_generation;
    m_running = false;
    m_pending.clear();
    m_in_flight = 0;
    m_result = {};
    m_last_result.clear();
    m_on_progress = nullptr;
    m_on_done = nullptr;
}

void PasswordLeakCheck::start(Vector<std::pair<String, String>> logins_and_passwords, Function<void(size_t, size_t)> on_progress, Function<void(Result const&)> on_done)
{
    if (m_running)
        return;

    m_pending.clear();
    m_result = {};
    m_result.total = logins_and_passwords.size();
    for (auto& [id, password] : logins_and_passwords) {
        auto hash = hash_of(password);
        auto prefix = MUST(hash.substring_from_byte_offset(0, 5));
        auto suffix = MUST(hash.substring_from_byte_offset(5));
        auto existing = m_pending.find_if([&](auto const& pending) { return pending.prefix == prefix; });
        if (existing != m_pending.end())
            existing->suffixes.append({ id, suffix });
        else
            m_pending.append({ prefix, { { id, suffix } } });
    }
    // NB: The passwords themselves are not kept.
    logins_and_passwords.clear();

    m_on_progress = move(on_progress);
    m_on_done = move(on_done);
    m_running = true;
    ++m_generation;
    if (m_pending.is_empty()) {
        finish();
        return;
    }
    for (size_t i = 0; i < maximum_requests_in_flight; ++i)
        ask_next();
}

void PasswordLeakCheck::ask_next()
{
    if (!m_running || m_pending.is_empty())
        return;
    auto pending = m_pending.take_first();

    // NB: Tests point the check at a server of their own.
    auto endpoint = Core::Environment::get("DUMANGO_PWNED_PASSWORDS_ENDPOINT"sv).value_or("https://api.pwnedpasswords.com/range/"sv);
    auto url = URL::Parser::basic_parse(ByteString::formatted("{}{}", endpoint, pending.prefix));
    ++m_in_flight;
    auto on_answer = [this, generation = m_generation, pending = move(pending)](Optional<ByteBuffer> body) {
        if (generation != m_generation)
            return;
        --m_in_flight;
        if (!body.has_value()) {
            m_result.failed = true;
        } else {
            StringView response { body->bytes() };
            for (auto const& [id, suffix] : pending.suffixes) {
                if (auto count = count_in_range_response(suffix, response); count > 0)
                    m_result.leaked.set(id, count);
                ++m_result.checked;
            }
        }
        if (m_on_progress)
            m_on_progress(m_result.checked, m_result.total);
        if (m_pending.is_empty() && m_in_flight == 0)
            finish();
        else
            ask_next();
    };
    if (!url.has_value()) {
        on_answer({});
        return;
    }
    // The service pads its answers with made-up hashes when asked, so their size says nothing about the prefix.
    static constexpr BrowserFetchHeader headers[] = { { "Add-Padding"sv, "true"sv } };
    fetch_for_browser(*url, maximum_response_size, move(on_answer), headers);
}

void PasswordLeakCheck::finish()
{
    m_running = false;
    m_result.finished_at = UnixDateTime::now();
    m_last_result = m_result;
    auto on_done = move(m_on_done);
    m_on_done = nullptr;
    m_on_progress = nullptr;
    if (on_done)
        on_done(*m_last_result);
}

}
