/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/AnyOf.h>
#include <AK/ScopeGuard.h>
#include <AK/StringBuilder.h>
#include <AK/Vector.h>
#include <LibURL/Parser.h>
#include <LibWeb/ContentBlockerRustFFI.h>
#include <LibWeb/Loader/ContentBlocker.h>

namespace Web {

ContentBlocker& ContentBlocker::the()
{
    static ContentBlocker& blocker = *new ContentBlocker;
    return blocker;
}

ContentBlocker::ContentBlocker() = default;

ContentBlocker::~ContentBlocker()
{
    ContentBlocking::FFI::rust_content_blocker_free(m_engine.load());
}

static StringView resource_type_to_adblock_request_type(ContentBlocker::ResourceType type)
{
    switch (type) {
    case ContentBlocker::ResourceType::Document:
        return "document"sv;
    case ContentBlocker::ResourceType::Font:
        return "font"sv;
    case ContentBlocker::ResourceType::Image:
        return "image"sv;
    case ContentBlocker::ResourceType::Media:
        return "media"sv;
    case ContentBlocker::ResourceType::Object:
        return "object"sv;
    case ContentBlocker::ResourceType::Other:
        return "other"sv;
    case ContentBlocker::ResourceType::Ping:
        return "ping"sv;
    case ContentBlocker::ResourceType::Script:
        return "script"sv;
    case ContentBlocker::ResourceType::Stylesheet:
        return "stylesheet"sv;
    case ContentBlocker::ResourceType::Subdocument:
        return "subdocument"sv;
    case ContentBlocker::ResourceType::WebSocket:
        return "websocket"sv;
    case ContentBlocker::ResourceType::XMLHttpRequest:
        return "xmlhttprequest"sv;
    }
    VERIFY_NOT_REACHED();
}

static ByteString serialized_url(URL::URL const& url)
{
    return url.serialize().to_byte_string();
}

static ByteString serialized_url_for_matching(URL::URL const& url)
{
    if (url.scheme() == "file"sv)
        return ByteString::formatted("http://local-file.invalid/{}", serialized_url(url));
    return serialized_url(url);
}

static Utf16String take_rust_utf16_string(ContentBlocking::FFI::ContentBlockerString rust_string)
{
    if (!rust_string.data)
        return {};

    ArmedScopeGuard free_string = [&] {
        ContentBlocking::FFI::rust_content_blocker_free_string(rust_string.data, rust_string.length);
    };

    auto maybe_string = Utf16String::try_from_utf8({ reinterpret_cast<char const*>(rust_string.data), rust_string.length });
    if (maybe_string.is_error())
        return {};
    return maybe_string.release_value();
}

static ErrorOr<String> join_lines(ReadonlySpan<Utf16FlyString> lines)
{
    StringBuilder builder;
    for (auto const& line : lines) {
        // NB: No rule can name a class or an ID with an unpaired surrogate. A page that has one keeps the rules for all
        //     its others.
        if (!line.view().validate())
            continue;
        builder.append(TRY(line.view().to_utf8()));
        builder.append('\n');
    }
    return builder.to_string();
}

static bool line_looks_like_supported_cosmetic_rule(StringView line)
{
    auto trimmed_line = line.trim_whitespace();
    if (trimmed_line.is_empty() || trimmed_line.starts_with('!') || trimmed_line.starts_with('['))
        return false;

    auto sharp_index = trimmed_line.find('#');
    if (!sharp_index.has_value())
        return false;

    auto after_sharp_index = *sharp_index + 1;
    if (after_sharp_index >= trimmed_line.length())
        return false;

    auto second_sharp_index = trimmed_line.find('#', after_sharp_index);
    if (!second_sharp_index.has_value())
        return false;

    auto between_sharps = trimmed_line.substring_view(after_sharp_index, *second_sharp_index - after_sharp_index);
    if (between_sharps.starts_with('@')) {
        if (*sharp_index == 0)
            return false;
        between_sharps = between_sharps.substring_view(1);
    }
    if (between_sharps.starts_with('?'))
        between_sharps = between_sharps.substring_view(1);

    return between_sharps.is_empty();
}

static bool rules_contain_cosmetic_rules(ReadonlyBytes rules_bytes)
{
    bool has_cosmetic_rules = false;
    StringView { rules_bytes }.for_each_split_view('\n', SplitBehavior::Nothing, [&](StringView line) {
        if (line_looks_like_supported_cosmetic_rule(line))
            has_cosmetic_rules = true;
    });
    return has_cosmetic_rules;
}

ErrorOr<void> ContentBlocker::set_patterns(ReadonlySpan<String> patterns)
{
    StringBuilder builder;
    for (auto const& pattern : patterns) {
        if (pattern.is_empty())
            continue;
        builder.append(pattern);
        builder.append('\n');
    }

    auto patterns_string = TRY(builder.to_string());
    auto patterns_bytes = patterns_string.bytes_as_string_view().bytes();
    return set_rules_from_bytes(patterns_bytes);
}

ErrorOr<void> ContentBlocker::set_rules_from_bytes(ReadonlyBytes rules_bytes)
{
    // NB: Only what the browser hands over can be an index, since an engine trusts it.
    if (ContentBlocking::FFI::rust_content_blocker_is_index(rules_bytes))
        return Error::from_string_literal("An index of rules has to come in a shared buffer");
    return set_rules(rules_bytes, {});
}

ErrorOr<void> ContentBlocker::set_rules_from_shared_buffer(Core::ImmutableSharedBuffer buffer)
{
    auto bytes = buffer.bytes();
    return set_rules(bytes, move(buffer));
}

ErrorOr<void> ContentBlocker::set_rules(ReadonlyBytes rules_bytes, Core::ImmutableSharedBuffer buffer)
{
    // OPTIMIZATION: Building an engine costs the same tokenizing and flatbuffer work whether or not there are any
    //               rules to put in it, and every caller already treats a missing engine as "nothing is blocked".
    //               Drop the engine instead of rebuilding an empty one.
    if (rules_bytes.is_empty()) {
        MutexLocker locker(m_mutex);
        ContentBlocking::FFI::rust_content_blocker_free(m_engine.exchange(nullptr));
        m_engine_data = {};
        m_has_cosmetic_rules = false;
        m_classes_named_by_no_rule.clear();
        m_ids_named_by_no_rule.clear();
        return {};
    }

    // The Hub hands over the index of the rules once it has built one, which loads without parsing them again.
    bool has_cosmetic_rules = false;
    void* engine = nullptr;
    if (ContentBlocking::FFI::rust_content_blocker_is_index(rules_bytes)) {
        engine = ContentBlocking::FFI::rust_content_blocker_create_from_index(rules_bytes, &has_cosmetic_rules);
    } else {
        engine = ContentBlocking::FFI::rust_content_blocker_create(rules_bytes);
        has_cosmetic_rules = rules_contain_cosmetic_rules(rules_bytes);
        // NB: This engine has a copy of what it needs. The rules lie in the buffer, so it goes only now.
        buffer = {};
    }
    if (!engine)
        return Error::from_string_literal("Failed to create content blocker");

    MutexLocker locker(m_mutex);
    // NB: The old engine reads the old data until it is gone.
    ContentBlocking::FFI::rust_content_blocker_free(m_engine.exchange(engine));
    m_engine_data = move(buffer);
    m_has_cosmetic_rules = has_cosmetic_rules;
    m_classes_named_by_no_rule.clear();
    m_ids_named_by_no_rule.clear();
    return {};
}

bool ContentBlocker::is_filtered(URL::URL const& url) const
{
    return is_filtered(url, url, ResourceType::Other);
}

bool ContentBlocker::is_filtered(URL::URL const& url, URL::URL const& source_url, Optional<Fetch::Infrastructure::Request::Destination> const& destination, Optional<Fetch::Infrastructure::Request::InitiatorType> const& initiator_type, Fetch::Infrastructure::Request::Mode mode) const
{
    return is_filtered(url, source_url_for_matching(source_url), resource_type_from_fetch_metadata(destination, initiator_type, mode));
}

bool ContentBlocker::is_filtered(URL::URL const& url, URL::URL const& source_url, ResourceType resource_type) const
{
    return check(url, source_url, resource_type, false).blocked;
}

ContentBlocker::Verdict ContentBlocker::check(URL::URL const& url, URL::URL const& source_url, Optional<Fetch::Infrastructure::Request::Destination> const& destination, Optional<Fetch::Infrastructure::Request::InitiatorType> const& initiator_type, Fetch::Infrastructure::Request::Mode mode) const
{
    // NB: A response in place of the real one passes no CORS check, so requests that need one are only blocked. A request
    //     loses its tracking parameters by a redirect, which only navigations and no-cors requests follow without one.
    bool want_redirect = mode != Fetch::Infrastructure::Request::Mode::CORS;
    auto verdict = check(url, source_url_for_matching(source_url), resource_type_from_fetch_metadata(destination, initiator_type, mode), want_redirect);
    if (mode != Fetch::Infrastructure::Request::Mode::Navigate && mode != Fetch::Infrastructure::Request::Mode::NoCORS)
        verdict.url_without_removed_parameters = {};
    return verdict;
}

ContentBlocker::Verdict ContentBlocker::check(URL::URL const& url, URL::URL const& source_url, ResourceType resource_type, bool want_redirect) const
{
    if (!has_rules())
        return {};

    if (url.scheme() == "data"sv)
        return {};

    auto url_string = serialized_url_for_matching(url);
    auto normalized_source_url = source_url_for_matching(source_url);
    auto source_url_string = serialized_url_for_matching(normalized_source_url);
    auto request_type = resource_type_to_adblock_request_type(resource_type);

    ContentBlocking::FFI::ContentBlockerString redirect_type {};
    ContentBlocking::FFI::ContentBlockerString redirect_body {};
    ContentBlocking::FFI::ContentBlockerString rewritten_url {};
    bool blocked = false;
    {
        MutexLocker locker(m_mutex);
        auto* engine = m_engine.load();
        if (!engine)
            return {};
        blocked = ContentBlocking::FFI::rust_content_blocker_check(
            engine,
            url_string.bytes(),
            source_url_string.bytes(),
            request_type.bytes(),
            &redirect_type,
            &redirect_body,
            &rewritten_url);
    }
    ScopeGuard free_strings = [&] {
        ContentBlocking::FFI::rust_content_blocker_free_string(redirect_type.data, redirect_type.length);
        ContentBlocking::FFI::rust_content_blocker_free_string(redirect_body.data, redirect_body.length);
        ContentBlocking::FFI::rust_content_blocker_free_string(rewritten_url.data, rewritten_url.length);
    };

    Verdict verdict { .blocked = blocked, .redirect = {} };
    if (!blocked && rewritten_url.length != 0) {
        // NB: Only the query changes, so the request stays with its origin.
        auto rewritten = URL::Parser::basic_parse(StringView { rewritten_url.data, rewritten_url.length });
        if (rewritten.has_value() && rewritten->origin().is_same_origin(url.origin()) && rewritten->path_segment_count() == url.path_segment_count() && *rewritten != url)
            verdict.url_without_removed_parameters = rewritten.release_value();
        return verdict;
    }
    if (!blocked || !want_redirect || redirect_type.length == 0)
        return verdict;

    auto body = ByteBuffer::copy(ReadonlyBytes { redirect_body.data, redirect_body.length });
    if (body.is_error())
        return verdict;
    verdict.redirect = Redirect {
        .mime_type = ByteString { StringView { redirect_type.data, redirect_type.length } },
        .body = body.release_value(),
    };
    return verdict;
}

Utf16String ContentBlocker::cosmetic_style_sheet_for_url(URL::URL const& url) const
{
    return cosmetic_style_sheet_for_url(url, {}, {});
}

Utf16String ContentBlocker::cosmetic_style_sheet_for_url(URL::URL const& url, ReadonlySpan<Utf16FlyString> classes, ReadonlySpan<Utf16FlyString> ids) const
{
    if (!has_cosmetic_rules())
        return {};

    auto url_string = serialized_url(url);
    auto classes_string = join_lines(classes);
    if (classes_string.is_error())
        return {};

    auto ids_string = join_lines(ids);
    if (ids_string.is_error())
        return {};

    auto classes_bytes = classes_string.value().bytes_as_string_view();
    auto ids_bytes = ids_string.value().bytes_as_string_view();

    MutexLocker locker(m_mutex);
    auto* engine = m_engine.load();
    if (!engine)
        return {};
    return take_rust_utf16_string(ContentBlocking::FFI::rust_content_blocker_cosmetic_css(
        engine,
        url_string.bytes(),
        classes_bytes.bytes(),
        ids_bytes.bytes()));
}

bool ContentBlocker::may_have_generic_cosmetic_selectors(ReadonlySpan<Utf16FlyString> classes, ReadonlySpan<Utf16FlyString> ids) const
{
    MutexLocker locker(m_mutex);
    return any_of(classes, [&](auto const& class_name) { return !m_classes_named_by_no_rule.contains(class_name); })
        || any_of(ids, [&](auto const& id) { return !m_ids_named_by_no_rule.contains(id); });
}

bool ContentBlocker::has_generic_cosmetic_selectors_for_url(URL::URL const& url, ReadonlySpan<Utf16FlyString> classes, ReadonlySpan<Utf16FlyString> ids) const
{
    if (!has_cosmetic_rules())
        return false;

    auto url_string = serialized_url(url);
    auto classes_string = join_lines(classes);
    if (classes_string.is_error())
        return false;

    auto ids_string = join_lines(ids);
    if (ids_string.is_error())
        return false;

    auto classes_bytes = classes_string.value().bytes_as_string_view();
    auto ids_bytes = ids_string.value().bytes_as_string_view();

    MutexLocker locker(m_mutex);
    auto* engine = m_engine.load();
    if (!engine)
        return false;
    auto selectors = ContentBlocking::FFI::rust_content_blocker_generic_cosmetic_selectors(
        engine,
        url_string.bytes(),
        classes_bytes.bytes(),
        ids_bytes.bytes());

    // OPTIMIZATION: The pages of a site use the same classes and ids over and over, and no rule names most of them.
    if (selectors == ContentBlocking::FFI::FfiGenericCosmeticSelectors::NamedByNoRule) {
        auto remember = [](HashTable<Utf16FlyString>& tokens, ReadonlySpan<Utf16FlyString> new_tokens) {
            if (tokens.size() + new_tokens.size() > max_remembered_tokens)
                tokens.clear();
            for (auto const& token : new_tokens)
                tokens.set(token);
        };
        remember(m_classes_named_by_no_rule, classes);
        remember(m_ids_named_by_no_rule, ids);
    }
    return selectors == ContentBlocking::FFI::FfiGenericCosmeticSelectors::HiddenOnPage;
}

Utf16String ContentBlocker::page_script_for_url(URL::URL const& url) const
{
    if (!has_cosmetic_rules())
        return {};

    auto url_string = serialized_url(url);

    MutexLocker locker(m_mutex);
    auto* engine = m_engine.load();
    if (!engine)
        return {};
    return take_rust_utf16_string(ContentBlocking::FFI::rust_content_blocker_page_script(engine, url_string.bytes()));
}

ContentBlocker::ResourceType ContentBlocker::resource_type_from_fetch_metadata(Optional<Fetch::Infrastructure::Request::Destination> const& destination, Optional<Fetch::Infrastructure::Request::InitiatorType> const& initiator_type, Fetch::Infrastructure::Request::Mode mode)
{
    using Fetch::Infrastructure::Request;

    if (mode == Request::Mode::WebSocket)
        return ResourceType::WebSocket;

    if (destination.has_value()) {
        switch (*destination) {
        case Request::Destination::Audio:
        case Request::Destination::Track:
        case Request::Destination::Video:
            return ResourceType::Media;
        case Request::Destination::Document:
            return ResourceType::Document;
        case Request::Destination::Embed:
        case Request::Destination::Object:
            return ResourceType::Object;
        case Request::Destination::Font:
            return ResourceType::Font;
        case Request::Destination::Frame:
        case Request::Destination::IFrame:
            return ResourceType::Subdocument;
        case Request::Destination::Image:
            return ResourceType::Image;
        case Request::Destination::AudioWorklet:
        case Request::Destination::PaintWorklet:
        case Request::Destination::Script:
        case Request::Destination::ServiceWorker:
        case Request::Destination::SharedWorker:
        case Request::Destination::Worker:
            return ResourceType::Script;
        case Request::Destination::Style:
            return ResourceType::Stylesheet;
        case Request::Destination::Text:
            return ResourceType::Other;
        case Request::Destination::JSON:
        case Request::Destination::Manifest:
        case Request::Destination::Report:
        case Request::Destination::WebIdentity:
        case Request::Destination::XSLT:
            return ResourceType::Other;
        }
        VERIFY_NOT_REACHED();
    }

    if (initiator_type.has_value()) {
        switch (*initiator_type) {
        case Request::InitiatorType::Audio:
        case Request::InitiatorType::Video:
        case Request::InitiatorType::Track:
            return ResourceType::Media;
        case Request::InitiatorType::Beacon:
        case Request::InitiatorType::Ping:
            return ResourceType::Ping;
        case Request::InitiatorType::Embed:
        case Request::InitiatorType::Object:
            return ResourceType::Object;
        case Request::InitiatorType::Fetch:
        case Request::InitiatorType::XMLHttpRequest:
            return ResourceType::XMLHttpRequest;
        case Request::InitiatorType::Font:
            return ResourceType::Font;
        case Request::InitiatorType::Frame:
        case Request::InitiatorType::IFrame:
            return ResourceType::Subdocument;
        case Request::InitiatorType::Image:
        case Request::InitiatorType::IMG:
            return ResourceType::Image;
        case Request::InitiatorType::Script:
            return ResourceType::Script;
        case Request::InitiatorType::CSS:
            return ResourceType::Stylesheet;
        case Request::InitiatorType::EarlyHint:
        case Request::InitiatorType::Body:
        case Request::InitiatorType::Input:
        case Request::InitiatorType::Link:
        case Request::InitiatorType::Other:
            return ResourceType::Other;
        }
        VERIFY_NOT_REACHED();
    }

    return ResourceType::Other;
}

URL::URL ContentBlocker::source_url_for_matching(URL::URL const& source_url)
{
    if (source_url.scheme() != "blob"sv)
        return source_url;

    auto parsed_url = URL::Parser::basic_parse(source_url.serialize_path());
    if (!parsed_url.has_value())
        return source_url;

    return parsed_url.release_value();
}

}
