/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteString.h>
#include <AK/Error.h>
#include <AK/String.h>
#include <AK/Vector.h>
#include <AK/kmalloc.h>
#include <LibWebView/Forward.h>

namespace WebView {

struct SavedAddress {
    String id;
    String name;
    String organization;
    String street;
    String postal_code;
    String city;
    String country;
    String email;
    String telephone;

    // A line that tells the address apart in a list, such as "Anna Muster, Hauptstraße 1, Berlin".
    String label() const;
    // The values by the kinds of field they fill, as LibWeb's address fields name them.
    void for_each_field(Function<void(StringView kind, String const& value)>) const;
};

// The addresses the user saved to fill in forms with. They are personal, so they are kept as the passwords are: in one
// file of the profile, sealed with the passwords' key, and readable only while the passwords are unlocked.
class WEBVIEW_API AddressStore {
public:
    AK_ALLOC_WITH_KMALLOC;

    explicit AddressStore(ByteString directory);

    ErrorOr<Vector<SavedAddress>> read(ProfileKey const&) const;
    ErrorOr<void> write(ProfileKey const&, Vector<SavedAddress> const&) const;

    ErrorOr<SavedAddress> save(ProfileKey const&, SavedAddress);
    ErrorOr<void> remove(ProfileKey const&, StringView id);

private:
    ByteString path() const;

    ByteString m_directory;
};

}
