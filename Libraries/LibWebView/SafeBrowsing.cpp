/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/StringBuilder.h>
#include <LibURL/Parser.h>
#include <LibURL/PublicSuffixData.h>
#include <LibWebView/SafeBrowsing.h>

namespace WebView {

static constexpr auto feed_list = to_array<SafeBrowsingFeed>({
    // NB: abuse.ch hands out URLhaus itself only with a personal key; malware-filter publishes its online domains freely.
    { "urlhaus"sv, "URLhaus (malware-filter)"sv, "https://malware-filter.gitlab.io/malware-filter/urlhaus-filter-domains-online.txt"sv, SafeBrowsingThreat::Malware, SafeBrowsingFeed::Format::Hosts },
    { "openphish"sv, "OpenPhish Community"sv, "https://raw.githubusercontent.com/openphish/public_feed/refs/heads/main/feed.txt"sv, SafeBrowsingThreat::Phishing },
    { "phishingdatabase"sv, "Phishing.Database"sv, "https://raw.githubusercontent.com/Phishing-Database/Phishing.Database/master/phishing-domains-ACTIVE.txt"sv, SafeBrowsingThreat::Phishing, SafeBrowsingFeed::Format::Hosts },
});

// FNV-1a with 64 bits: fast enough for lists of hundreds of thousands of entries at startup, and wide enough that a
// false match is as good as impossible.
u64 SafeBrowsing::expression_hash(StringView expression)
{
    u64 hash = 0xcbf29ce484222325;
    for (auto byte : expression.bytes()) {
        hash ^= byte;
        hash *= 0x100000001b3;
    }
    return hash;
}

ReadonlySpan<SafeBrowsingFeed> SafeBrowsing::feeds()
{
    return feed_list;
}

static Optional<String> canonical_host(URL::URL const& url)
{
    if (!url.scheme().is_one_of("http"sv, "https"sv) || !url.host().has_value())
        return {};
    // NB: The URL parser gives a domain in lowercase ASCII already.
    ByteString host = url.serialized_host();
    // A trailing dot names the same host.
    while (host.ends_with('.'))
        host = host.substring(0, host.length() - 1);
    if (host.is_empty())
        return {};
    return MUST(String::from_byte_string(host));
}

static String canonical_path(URL::URL const& url)
{
    auto path = url.serialize_path().to_byte_string();
    if (path.is_empty())
        path = "/";
    return MUST(String::from_byte_string(path));
}

Optional<String> SafeBrowsing::canonical_expression(URL::URL const& url)
{
    auto host = canonical_host(url);
    if (!host.has_value())
        return {};
    StringBuilder builder;
    builder.append(*host);
    builder.append(canonical_path(url));
    if (auto query = url.query(); query.has_value() && !query->is_empty())
        builder.appendff("?{}", *query);
    return builder.to_string_without_validation();
}

// https://developers.google.com/safe-browsing/v4/urls-hashing#suffixprefix-expressions
Vector<String> SafeBrowsing::lookup_expressions(URL::URL const& url)
{
    Vector<String> expressions;
    auto host = canonical_host(url);
    if (!host.has_value())
        return expressions;

    // The host, and the domains above it, at most five in all, without the public suffix itself.
    Vector<StringView> hosts;
    hosts.append(*host);
    if (url.host()->is_domain()) {
        auto host_view = host->bytes_as_string_view();
        auto labels = host_view.split_view('.');
        // NB: The domains are formed from the last five labels, each without its leading label in turn.
        size_t first = labels.size() > 5 ? labels.size() - 5 : 1;
        size_t offset = 0;
        for (size_t i = 0; i < labels.size(); ++i) {
            if (i >= first && i + 1 < labels.size()) {
                auto domain = host_view.substring_view(offset);
                if (!URL::PublicSuffixData::is_matching_public_suffix(domain, URL::PublicSuffixData::IncludeStarRule::Yes))
                    hosts.append(domain);
            }
            offset += labels[i].length() + 1;
        }
    }

    // The path with its query, the path, the root, and up to three more leading directories.
    auto path = canonical_path(url);
    Vector<String> paths;
    if (auto query = url.query(); query.has_value() && !query->is_empty())
        paths.append(MUST(String::formatted("{}?{}", path, *query)));
    paths.append(path);
    paths.append("/"_string);
    auto directories = path.bytes_as_string_view().split_view('/');
    StringBuilder prefix;
    prefix.append('/');
    for (size_t i = 0; i + 1 < directories.size() && i < 3; ++i) {
        prefix.appendff("{}/", directories[i]);
        paths.append(prefix.to_string_without_validation());
    }

    for (auto const& expression_host : hosts) {
        for (auto const& expression_path : paths) {
            auto expression = MUST(String::formatted("{}{}", expression_host, expression_path));
            if (!expressions.contains_slow(expression))
                expressions.append(move(expression));
        }
    }
    return expressions;
}

void SafeBrowsing::set_feed_contents(StringView identifier, StringView text)
{
    auto feed = find_value(feed_list, [&](auto const& feed) { return feed.identifier == identifier; });
    if (!feed.has_value())
        return;

    FeedEntries entries { feed->threat, feed->name, {} };
    // NB: A list has about one entry per 22 bytes, and its table grows only once this way.
    entries.expressions.ensure_capacity(text.length() / 22);
    text.for_each_split_view('\n', SplitBehavior::Nothing, [&](StringView line) {
        line = line.trim_whitespace();
        if (line.is_empty() || line.starts_with('#'))
            return;

        Optional<String> expression;
        if (feed->format == SafeBrowsingFeed::Format::Hosts) {
            // NB: A host list is read as it is, as parsing hundreds of thousands of URLs would slow the start down. Hosts
            //     are compared in lowercase without a trailing dot.
            // NB: A line that is a whole URL stands for its host.
            if (line.contains('/')) {
                auto url = URL::Parser::basic_parse(line.contains("://"sv) ? line : MUST(String::formatted("http://{}", line)));
                if (auto host = url.has_value() ? canonical_host(*url) : Optional<String> {}; host.has_value())
                    expression = MUST(String::formatted("{}/", *host));
            } else {
                auto host = line.trim("."sv, TrimMode::Right);
                if (host.is_empty() || host.contains(' '))
                    return;
                // NB: The hash of the lowercase host and its slash, the same as of that expression, without making it.
                u64 hash = expression_hash(""sv);
                for (auto byte : host.bytes())
                    hash = (hash ^ to_ascii_lowercase(byte)) * 0x100000001b3;
                entries.expressions.set((hash ^ '/') * 0x100000001b3);
                return;
            }
        } else {
            // NB: Some feeds leave out the scheme, which matters not, as no expression has one.
            auto url = line.contains("://"sv) ? URL::Parser::basic_parse(line) : URL::Parser::basic_parse(MUST(String::formatted("http://{}", line)));
            if (url.has_value())
                expression = canonical_expression(*url);
        }
        if (expression.has_value())
            entries.expressions.set(expression_hash(*expression));
    });
    m_feeds.set(feed->identifier, move(entries));
}

size_t SafeBrowsing::listed_count() const
{
    size_t count = 0;
    for (auto const& feed : m_feeds)
        count += feed.value.expressions.size();
    return count;
}

size_t SafeBrowsing::entry_count(StringView identifier) const
{
    auto feed = m_feeds.get(identifier);
    return feed.has_value() ? feed->expressions.size() : 0;
}

Optional<SafeBrowsingMatch> SafeBrowsing::check(URL::URL const& url) const
{
    auto host = canonical_host(url);
    if (!host.has_value())
        return {};

    if (auto expression = canonical_expression(url); expression.has_value() && m_allowed_expressions.contains(*expression))
        return {};

    if (m_reported_hosts.contains(*host))
        return SafeBrowsingMatch { SafeBrowsingThreat::ReportedByUser, {} };

    for (auto const& expression : lookup_expressions(url)) {
        auto hash = expression_hash(expression);
        for (auto const& [identifier, feed] : m_feeds) {
            if (feed.expressions.contains(hash))
                return SafeBrowsingMatch { feed.threat, feed.name };
        }
    }
    return {};
}

void SafeBrowsing::set_reported_hosts(HashTable<String> hosts)
{
    m_reported_hosts = move(hosts);
}

void SafeBrowsing::allow_until_quit(URL::URL const& url)
{
    if (auto expression = canonical_expression(url); expression.has_value())
        m_allowed_expressions.set(expression.release_value());
}

}
