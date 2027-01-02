/*
 * Copyright (c) 2024, Andrew Kaster <andrew@ladybird.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibIPC/Decoder.h>
#include <LibIPC/Encoder.h>
#include <LibURL/Site.h>
#include <LibWebCommon/StorageAPI/StorageKey.h>

namespace Web::StorageAPI {

StorageKey obtain_a_storage_key_for_non_storage_purposes(URL::Origin const& origin, Optional<URL::Origin> const& top_level_origin)
{
    // NOTE: This function exists as there are cases where we don't have the full environment object, but we still need to obtain a storage key.
    StorageKey key { origin };

    // AD-HOC: Client-Side Storage Partitioning. An origin embedded by a page of another site gets the key of that
    //         site's partition, so that what goes by the key, such as a BroadcastChannel, stays within it.
    // NB: A page without a site, such as a local file, is of another site than everything it embeds too. All such pages
    //     share one partition: one for each page would be left behind in the storage forever.
    if (top_level_origin.has_value() && !origin.is_opaque() && !top_level_origin->is_same_site(origin)) {
        auto site = URL::Site::serialize_for_partitioning(*top_level_origin);
        key.top_level_site = site.has_value() ? site->to_utf8() : "null"_string;
    }
    return key;
}

// https://storage.spec.whatwg.org/#obtain-a-storage-key
Optional<StorageKey> obtain_a_storage_key(URL::Origin const& origin, Optional<URL::Origin> const& top_level_origin)
{
    // 1. Let key be the result of running obtain a storage key for non-storage purposes with environment.
    // NB: The caller ran step 1; this is its key's origin.
    auto key = obtain_a_storage_key_for_non_storage_purposes(origin, top_level_origin);

    // AD-HOC: "file://" URLs are opaque, but other browsers support storage on "file://" URLs.
    if (key.origin.is_opaque_file_origin())
        key.origin = URL::Origin { "file"_string, String {}, {} };

    // 2. If key's origin is an opaque origin, then return failure.
    if (key.origin.is_opaque())
        return {};

    // FIXME: 3. If the user has disabled storage, then return failure.

    // 4. Return key.
    return key;
}

StorageKeyParts parts_of_storage_key_string(StringView key)
{
    if (auto separator = key.find('^'); separator.has_value())
        return { key.substring_view(0, *separator), key.substring_view(*separator + 1) };
    return { key, {} };
}

}

namespace IPC {

template<>
ErrorOr<void> encode(Encoder& encoder, Web::StorageAPI::StorageKey const& key)
{
    TRY(encoder.encode(key.origin));
    TRY(encoder.encode(key.top_level_site));
    return {};
}

template<>
ErrorOr<Web::StorageAPI::StorageKey> decode(Decoder& decoder)
{
    auto origin = TRY(decoder.decode<URL::Origin>());
    auto top_level_site = TRY(decoder.decode<Optional<String>>());
    return Web::StorageAPI::StorageKey { move(origin), move(top_level_site) };
}

}
