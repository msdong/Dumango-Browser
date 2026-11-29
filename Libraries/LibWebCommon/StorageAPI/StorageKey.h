/*
 * Copyright (c) 2024, Andrew Kaster <andrew@ladybird.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Optional.h>
#include <AK/String.h>
#include <AK/Traits.h>
#include <LibGC/Forward.h>
#include <LibIPC/Forward.h>
#include <LibURL/Origin.h>
#include <LibWebCommon/Export.h>

namespace Web::StorageAPI {

// https://storage.spec.whatwg.org/#storage-keys
struct StorageKey {

    // A storage key is a tuple consisting of an origin (an origin). [HTML]
    // NOTE: This is expected to change; see Client-Side Storage Partitioning https://privacycg.github.io/storage-partitioning/.
    URL::Origin origin;

    // AD-HOC: Client-Side Storage Partitioning. An origin that a page of another site embeds keeps its storage apart for
    //         each top-level site, so that it cannot recognize the user across sites. This is the top-level site then.
    Optional<String> top_level_site {};

    String to_string() const
    {
        if (!top_level_site.has_value())
            return origin.serialize();
        return MUST(String::formatted("{}^{}", origin.serialize(), *top_level_site));
    }

    friend bool operator==(StorageKey const& a, StorageKey const& b)
    {
        // To determine whether a storage key A equals storage key B, run these steps:
        // 1. If A’s origin is not same origin with B’s origin, then return false.
        // 2. Return true.
        return a.origin.is_same_origin(b.origin) && a.top_level_site == b.top_level_site;
    }
};

WEBCOMMON_API StorageKey obtain_a_storage_key_for_non_storage_purposes(URL::Origin const&, Optional<URL::Origin> const& top_level_origin = {});

// Steps 2 to 4 of "obtain a storage key", for a caller that has the environment's origin in hand. Every process
// that names a bottle goes through this, so they all name it the same way.
// The top-level origin is the one of the environment's top-level document, where it has one.
WEBCOMMON_API Optional<StorageKey> obtain_a_storage_key(URL::Origin const&, Optional<URL::Origin> const& top_level_origin = {});

// The origin of a storage key's string and, for a partitioned one, its top-level site.
struct StorageKeyParts {
    StringView origin;
    Optional<StringView> top_level_site;
};
WEBCOMMON_API StorageKeyParts parts_of_storage_key_string(StringView);

}

namespace AK {

template<>
struct Traits<Web::StorageAPI::StorageKey> : public DefaultTraits<Web::StorageAPI::StorageKey> {
    static unsigned hash(Web::StorageAPI::StorageKey const& key)
    {
        auto hash = Traits<URL::Origin>::hash(key.origin);
        if (key.top_level_site.has_value())
            hash = pair_int_hash(hash, key.top_level_site->hash());
        return hash;
    }
};

}

namespace IPC {

template<>
WEBCOMMON_API ErrorOr<void> encode(Encoder&, Web::StorageAPI::StorageKey const&);

template<>
WEBCOMMON_API ErrorOr<Web::StorageAPI::StorageKey> decode(Decoder&);

}

GC_UNTRACED_CAPTURE(Web::StorageAPI::StorageKey);
