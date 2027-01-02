/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/StringBuilder.h>
#include <LibWeb/DOM/Document.h>
#include <LibWeb/HTML/AddressFields.h>
#include <LibWeb/HTML/HTMLFormElement.h>
#include <LibWeb/HTML/HTMLInputElement.h>

namespace Web::HTML {

void AddressField::visit_edges(GC::Cell::Visitor& visitor) const
{
    visitor.visit(input);
}

static constexpr Array address_field_kind_names {
    "name"sv,
    "given-name"sv,
    "family-name"sv,
    "organization"sv,
    "street-address"sv,
    "postal-code"sv,
    "address-level2"sv,
    "country-name"sv,
    "email"sv,
    "tel"sv,
};

StringView address_field_kind_name(AddressFieldKind kind)
{
    return address_field_kind_names[to_underlying(kind)];
}

Optional<AddressFieldKind> address_field_kind_from_name(StringView name)
{
    for (size_t i = 0; i < address_field_kind_names.size(); ++i) {
        if (address_field_kind_names[i] == name)
            return static_cast<AddressFieldKind>(i);
    }
    return {};
}

// https://html.spec.whatwg.org/multipage/form-control-infrastructure.html#autofill-field
static Optional<AddressFieldKind> kind_from_autocomplete_token(Utf16String const& token)
{
    auto lowered = token.to_utf8().to_ascii_lowercase();
    auto matches = [&](StringView name) { return lowered == name; };
    if (matches("name"sv))
        return AddressFieldKind::Name;
    if (matches("given-name"sv))
        return AddressFieldKind::GivenName;
    if (matches("family-name"sv))
        return AddressFieldKind::FamilyName;
    if (matches("organization"sv))
        return AddressFieldKind::Organization;
    if (matches("street-address"sv) || matches("address-line1"sv))
        return AddressFieldKind::Street;
    if (matches("postal-code"sv))
        return AddressFieldKind::PostalCode;
    if (matches("address-level2"sv))
        return AddressFieldKind::City;
    if (matches("country-name"sv) || matches("country"sv))
        return AddressFieldKind::Country;
    if (matches("email"sv))
        return AddressFieldKind::Email;
    if (matches("tel"sv) || matches("tel-national"sv))
        return AddressFieldKind::Telephone;
    return {};
}

// The words of a field's name or ID, in lowercase: "billing_firstName" is "billing", "first" and "name", and
// "firstname" too, as names join words in every way.
static Vector<ByteString> words_of(String const& identifier)
{
    Vector<ByteString> words;
    StringBuilder word;
    StringBuilder joined;
    auto flush = [&] {
        if (!word.is_empty())
            words.append(word.to_byte_string());
        word.clear();
    };
    u32 previous = 0;
    for (auto code_point : identifier.code_points()) {
        if (!is_ascii_alphanumeric(code_point) && code_point < 0x80) {
            flush();
            previous = 0;
            continue;
        }
        if (is_ascii_upper_alpha(code_point) && previous && is_ascii_lower_alpha(previous))
            flush();
        word.append_code_point(to_ascii_lowercase(code_point));
        joined.append_code_point(to_ascii_lowercase(code_point));
        previous = code_point;
    }
    flush();
    words.append(joined.to_byte_string());
    return words;
}

static Optional<AddressFieldKind> kind_from_identifier(String const& identifier)
{
    if (identifier.is_empty())
        return {};
    auto words = words_of(identifier);
    auto has = [&](std::initializer_list<StringView> candidates) {
        for (auto const& word : words) {
            for (auto candidate : candidates) {
                if (word == candidate)
                    return true;
            }
        }
        return false;
    };
    auto joined = words.last();
    auto contains = [&](std::initializer_list<StringView> candidates) {
        for (auto candidate : candidates) {
            if (joined.contains(candidate))
                return true;
        }
        return false;
    };

    // NB: The more particular names come first, as "firstname" holds "name" too.
    if (has({ "vorname"sv, "fname"sv, "given"sv }) || contains({ "firstname"sv, "givenname"sv, "vorname"sv }))
        return AddressFieldKind::GivenName;
    if (has({ "nachname"sv, "lname"sv, "surname"sv, "family"sv }) || contains({ "lastname"sv, "familyname"sv, "nachname"sv, "surname"sv }))
        return AddressFieldKind::FamilyName;
    if (has({ "plz"sv, "zip"sv, "postleitzahl"sv }) || contains({ "postalcode"sv, "postcode"sv, "zipcode"sv, "postleitzahl"sv }))
        return AddressFieldKind::PostalCode;
    if (has({ "email"sv, "mail"sv }) || contains({ "email"sv }))
        return AddressFieldKind::Email;
    if (has({ "tel"sv, "phone"sv, "telefon"sv, "mobile"sv, "handy"sv, "telephone"sv }) || contains({ "phone"sv, "telefon"sv }))
        return AddressFieldKind::Telephone;
    if (has({ "firma"sv, "company"sv, "organization"sv, "organisation"sv, "unternehmen"sv }))
        return AddressFieldKind::Organization;
    if (has({ "strasse"sv, "street"sv, "address"sv, "adresse"sv, "addr"sv, "anschrift"sv }) || contains({ "strasse"sv, "street"sv, "address1"sv, "addressline1"sv }))
        return AddressFieldKind::Street;
    if (has({ "ort"sv, "city"sv, "stadt"sv, "town"sv, "wohnort"sv, "locality"sv }))
        return AddressFieldKind::City;
    if (has({ "land"sv, "country"sv }))
        return AddressFieldKind::Country;
    if (has({ "name"sv, "fullname"sv }) && words.size() <= 3)
        return AddressFieldKind::Name;
    return {};
}

Optional<AddressFieldKind> address_field_kind(HTMLInputElement const& input)
{
    using enum HTMLInputElement::TypeAttributeState;
    auto type = input.type_state();
    if (type != Text && type != Email && type != Telephone)
        return {};

    for (auto const& token : input.autocomplete_tokens()) {
        // NB: A field that turns autofill off, or asks for a sign-in, is no address field.
        if (token.equals_ignoring_ascii_case(u"off"sv) || token.equals_ignoring_ascii_case(u"username"sv) || token.equals_ignoring_ascii_case(u"current-password"sv))
            return {};
        if (auto kind = kind_from_autocomplete_token(token); kind.has_value())
            return kind;
    }

    if (type == Email)
        return AddressFieldKind::Email;
    if (type == Telephone)
        return AddressFieldKind::Telephone;
    if (auto kind = kind_from_identifier(input.attribute(AttributeNames::name).value_or({}).to_utf8()); kind.has_value())
        return kind;
    return kind_from_identifier(input.attribute(AttributeNames::id).value_or({}).to_utf8());
}

static GC::RootVector<AddressField> address_fields_from(GC::RootVector<GC::Ref<HTMLInputElement>> const& inputs)
{
    GC::RootVector<AddressField> fields;
    for (auto const& input : inputs) {
        if (input->type_state() == HTMLInputElement::TypeAttributeState::Password)
            return {};
        if (input->is_actually_disabled() || !input->is_mutable())
            continue;
        if (auto kind = address_field_kind(input); kind.has_value())
            fields.append({ input, *kind });
    }
    return fields;
}

GC::RootVector<AddressField> address_fields_around(HTMLInputElement& input)
{
    GC::RootVector<GC::Ref<HTMLInputElement>> inputs;
    if (auto* form = input.form()) {
        for (auto const& element : form->get_submittable_elements()) {
            if (auto* control = as_if<HTMLInputElement>(*element))
                inputs.append(*control);
        }
    } else {
        input.document().for_each_in_inclusive_subtree_of_type<HTMLInputElement>([&](auto& element) {
            if (!element.form())
                inputs.append(element);
            return TraversalDecision::Continue;
        });
    }
    return address_fields_from(inputs);
}

}
