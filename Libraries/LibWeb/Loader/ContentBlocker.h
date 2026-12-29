/*
 * Copyright (c) 2021, Andreas Kling <andreas@ladybird.org>
 * Copyright (c) 2025, Tim Ledbetter <tim.ledbetter@ladybird.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/ByteString.h>
#include <AK/Error.h>
#include <AK/HashTable.h>
#include <AK/Noncopyable.h>
#include <AK/String.h>
#include <AK/Utf16FlyString.h>
#include <AK/Utf16String.h>
#include <AK/kmalloc.h>
#include <LibCore/ImmutableSharedBuffer.h>
#include <LibURL/URL.h>
#include <LibWeb/Export.h>
#include <LibWeb/Fetch/Infrastructure/HTTP/Requests.h>

namespace Web {

class WEB_API ContentBlocker {
    AK_MAKE_NONCOPYABLE(ContentBlocker);
    AK_MAKE_NONMOVABLE(ContentBlocker);

public:
    AK_ALLOC_WITH_KMALLOC;

    enum class ResourceType : u8 {
        Document,
        Font,
        Image,
        Media,
        Object,
        Other,
        Ping,
        Script,
        Stylesheet,
        Subdocument,
        WebSocket,
        XMLHttpRequest,
    };

    static ContentBlocker& the();

    bool has_rules() const { return m_engine.load(AK::MemoryOrder::memory_order_relaxed) != nullptr; }
    bool has_cosmetic_rules() const { return m_has_cosmetic_rules.load(AK::MemoryOrder::memory_order_relaxed); }

    // What a `$redirect` rule loads in place of a request it blocks.
    struct Redirect {
        ByteString mime_type;
        ByteBuffer body;
    };
    struct Verdict {
        bool blocked { false };
        Optional<Redirect> redirect;
        // The URL of a request that is not blocked, without the tracking parameters that `$removeparam` rules take out.
        Optional<URL::URL> url_without_removed_parameters {};
    };
    Verdict check(URL::URL const&, URL::URL const& source_url, Optional<Fetch::Infrastructure::Request::Destination> const&, Optional<Fetch::Infrastructure::Request::InitiatorType> const&, Fetch::Infrastructure::Request::Mode) const;

    bool is_filtered(URL::URL const&) const;
    bool is_filtered(URL::URL const&, URL::URL const& source_url, ResourceType) const;
    bool is_filtered(URL::URL const&, URL::URL const& source_url, Optional<Fetch::Infrastructure::Request::Destination> const&, Optional<Fetch::Infrastructure::Request::InitiatorType> const&, Fetch::Infrastructure::Request::Mode) const;
    ErrorOr<void> set_patterns(ReadonlySpan<String>);
    ErrorOr<void> set_rules_from_bytes(ReadonlyBytes);
    // Like the above, but an engine made from an index keeps reading the buffer, which other processes read as well.
    ErrorOr<void> set_rules_from_shared_buffer(Core::ImmutableSharedBuffer);

    Utf16String cosmetic_style_sheet_for_url(URL::URL const&) const;
    Utf16String cosmetic_style_sheet_for_url(URL::URL const&, ReadonlySpan<Utf16FlyString> classes, ReadonlySpan<Utf16FlyString> ids) const;
    // Whether a rule may name one of the classes or ids. If not, no page has generic cosmetic selectors for them.
    bool may_have_generic_cosmetic_selectors(ReadonlySpan<Utf16FlyString> classes, ReadonlySpan<Utf16FlyString> ids) const;
    bool has_generic_cosmetic_selectors_for_url(URL::URL const&, ReadonlySpan<Utf16FlyString> classes, ReadonlySpan<Utf16FlyString> ids) const;
    // The script a document at the URL runs before its own: the scriptlets of `##+js(...)` rules and the cosmetic rules
    // that CSS cannot express. Empty where there are none.
    Utf16String page_script_for_url(URL::URL const&) const;

    static ResourceType resource_type_from_fetch_metadata(Optional<Fetch::Infrastructure::Request::Destination> const&, Optional<Fetch::Infrastructure::Request::InitiatorType> const&, Fetch::Infrastructure::Request::Mode);
    static URL::URL source_url_for_matching(URL::URL const&);

private:
    Verdict check(URL::URL const&, URL::URL const& source_url, ResourceType, bool want_redirect) const;

    ContentBlocker();
    ~ContentBlocker();

    // Agents on any thread ask, and the engine is not one that several threads can use at once. The atomics let a check
    // for no rules at all skip the lock.
    mutable Mutex m_mutex;
    Atomic<bool> m_has_cosmetic_rules { false };
    Atomic<void*> m_engine { nullptr };
    // What the engine reads, if it is not its own.
    Core::ImmutableSharedBuffer m_engine_data;
    // Classes and ids that were looked up in the engine and that none of its generic cosmetic rules names. Only the
    // main thread, which looks them up for its documents, may touch these.
    static constexpr size_t max_remembered_tokens = 8192;
    mutable HashTable<Utf16FlyString> m_classes_named_by_no_rule;
    mutable HashTable<Utf16FlyString> m_ids_named_by_no_rule;

    ErrorOr<void> set_rules(ReadonlyBytes, Core::ImmutableSharedBuffer);
};

}
