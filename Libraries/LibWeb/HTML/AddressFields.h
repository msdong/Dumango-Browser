/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Optional.h>
#include <AK/StringView.h>
#include <LibGC/Cell.h>
#include <LibGC/Ptr.h>
#include <LibGC/RootVector.h>
#include <LibWeb/Forward.h>

namespace Web::HTML {

// What a field of an address form asks for, as the browser's saved addresses hold it.
enum class AddressFieldKind : u8 {
    Name,
    GivenName,
    FamilyName,
    Organization,
    Street,
    PostalCode,
    City,
    Country,
    Email,
    Telephone,
};

struct AddressField {
    GC::Ref<HTMLInputElement> input;
    AddressFieldKind kind;

    void visit_edges(GC::Cell::Visitor&) const;
};

// The kind of the field, by its autocomplete tokens or else by its name and ID, or none for a field that asks for
// something else.
Optional<AddressFieldKind> address_field_kind(HTMLInputElement const&);
StringView address_field_kind_name(AddressFieldKind);
Optional<AddressFieldKind> address_field_kind_from_name(StringView);

// The address fields of the input's form, or of the inputs without a form in its document. A form with a password
// field signs in or creates an account, which the password manager looks after, and has none.
GC::RootVector<AddressField> address_fields_around(HTMLInputElement&);

}
