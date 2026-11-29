/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/JsonValue.h>
#include <AK/LexicalPath.h>
#include <AK/Memory.h>
#include <AK/Random.h>
#include <AK/StringBuilder.h>
#include <LibCore/Directory.h>
#include <LibCore/File.h>
#include <LibCrypto/Cipher/AESGCM.h>
#include <LibFileSystem/FileSystem.h>
#include <LibWebView/AddressStore.h>
#include <LibWebView/ProfileKey.h>

namespace WebView {

// NB: The file is small, and one far larger is damaged or not ours.
static constexpr size_t maximum_file_size = 4 * MiB;
static constexpr size_t maximum_addresses = 100;

String SavedAddress::label() const
{
    StringBuilder builder;
    for (auto const* part : { &name, &organization, &street, &city, &email }) {
        if (part->is_empty())
            continue;
        if (!builder.is_empty())
            builder.append(", "sv);
        builder.append(*part);
    }
    return builder.to_string_without_validation();
}

void SavedAddress::for_each_field(Function<void(StringView, String const&)> callback) const
{
    callback("name"sv, name);
    // NB: The last word of the name is the family name, as forms that ask for both expect.
    if (auto space = name.bytes_as_string_view().find_last(' '); space.has_value()) {
        callback("given-name"sv, MUST(String::from_utf8(name.bytes_as_string_view().substring_view(0, *space).trim_whitespace())));
        callback("family-name"sv, MUST(String::from_utf8(name.bytes_as_string_view().substring_view(*space + 1))));
    } else {
        callback("given-name"sv, name);
    }
    callback("organization"sv, organization);
    callback("street-address"sv, street);
    callback("postal-code"sv, postal_code);
    callback("address-level2"sv, city);
    callback("country-name"sv, country);
    callback("email"sv, email);
    callback("tel"sv, telephone);
}

AddressStore::AddressStore(ByteString directory)
    : m_directory(move(directory))
{
}

ByteString AddressStore::path() const
{
    return LexicalPath::join(m_directory, "Addresses.sealed"sv).string();
}

static String field(JsonObject const& object, StringView key)
{
    return object.get_string(key).value_or({});
}

ErrorOr<Vector<SavedAddress>> AddressStore::read(ProfileKey const& key) const
{
    if (key.is_locked())
        return Error::from_string_literal("The passwords are locked");
    if (m_directory.is_empty() || !FileSystem::exists(path()))
        return Vector<SavedAddress> {};

    auto file = TRY(Core::File::open(path(), Core::File::OpenMode::Read));
    if (TRY(file->size()) > maximum_file_size)
        return Error::from_string_literal("The address file is too large");
    auto sealed = TRY(file->read_until_eof());
    auto plaintext = TRY(Crypto::Cipher::aes_256_gcm_open(key.key(), sealed));
    ScopeGuard forget = [&] { secure_zero(plaintext.data(), plaintext.size()); };

    auto json = TRY(JsonValue::from_string(StringView { plaintext.bytes() }));
    if (!json.is_array())
        return Error::from_string_literal("The address file is damaged");

    Vector<SavedAddress> addresses;
    for (auto const& entry : json.as_array().values()) {
        if (!entry.is_object())
            continue;
        auto const& object = entry.as_object();
        addresses.append({
            .id = field(object, "id"sv),
            .name = field(object, "name"sv),
            .organization = field(object, "organization"sv),
            .street = field(object, "street"sv),
            .postal_code = field(object, "postalCode"sv),
            .city = field(object, "city"sv),
            .country = field(object, "country"sv),
            .email = field(object, "email"sv),
            .telephone = field(object, "telephone"sv),
        });
    }
    return addresses;
}

ErrorOr<void> AddressStore::write(ProfileKey const& key, Vector<SavedAddress> const& addresses) const
{
    if (key.is_locked())
        return Error::from_string_literal("The passwords are locked");
    if (m_directory.is_empty())
        return {};

    JsonArray entries;
    for (auto const& address : addresses) {
        JsonObject object;
        object.set("id"sv, address.id);
        object.set("name"sv, address.name);
        object.set("organization"sv, address.organization);
        object.set("street"sv, address.street);
        object.set("postalCode"sv, address.postal_code);
        object.set("city"sv, address.city);
        object.set("country"sv, address.country);
        object.set("email"sv, address.email);
        object.set("telephone"sv, address.telephone);
        TRY(entries.append(move(object)));
    }
    auto plaintext = entries.serialized();
    auto sealed = TRY(Crypto::Cipher::aes_256_gcm_seal(key.key(), plaintext.bytes()));

    // NB: The new file replaces the old one whole, and only the user can read it.
    TRY(Core::Directory::create(LexicalPath { m_directory }, Core::Directory::CreateDirectories::Yes, 0700));
    auto temporary_path = ByteString::formatted("{}.new", path());
    {
        auto file = TRY(Core::File::open(temporary_path, Core::File::OpenMode::Write | Core::File::OpenMode::Truncate, 0600));
        TRY(file->write_until_depleted(sealed.bytes()));
    }
    if (auto moved = FileSystem::move_file(path(), temporary_path, FileSystem::PreserveMode::Nothing); moved.is_error()) {
        (void)FileSystem::remove(temporary_path, FileSystem::RecursionMode::Disallowed);
        return moved.release_error();
    }
    return {};
}

static String trimmed(String const& value)
{
    auto view = value.bytes_as_string_view().trim_whitespace();
    // NB: A field holds one line; a line break would end up in the form as something else.
    StringBuilder builder;
    for (auto code_point : Utf8View { view }) {
        if (code_point >= 0x20 && code_point != 0x7f)
            builder.append_code_point(code_point);
    }
    auto result = builder.to_string_without_validation();
    return result.bytes().size() > 200 ? MUST(String::from_utf8(result.bytes_as_string_view().substring_view(0, 200))) : result;
}

ErrorOr<SavedAddress> AddressStore::save(ProfileKey const& key, SavedAddress address)
{
    for (auto* part : { &address.name, &address.organization, &address.street, &address.postal_code, &address.city, &address.country, &address.email, &address.telephone })
        *part = trimmed(*part);

    auto addresses = TRY(read(key));
    if (address.id.is_empty()) {
        if (addresses.size() >= maximum_addresses)
            return Error::from_string_literal("Too many addresses");
        u8 random[12];
        fill_with_random({ random, sizeof(random) });
        StringBuilder id;
        for (auto byte : random)
            id.appendff("{:02x}", byte);
        address.id = id.to_string_without_validation();
        addresses.append(address);
    } else {
        auto existing = addresses.find_if([&](auto const& saved) { return saved.id == address.id; });
        if (existing == addresses.end())
            return Error::from_string_literal("No such address");
        *existing = address;
    }
    TRY(write(key, addresses));
    return address;
}

ErrorOr<void> AddressStore::remove(ProfileKey const& key, StringView id)
{
    auto addresses = TRY(read(key));
    addresses.remove_all_matching([&](auto const& address) { return address.id == id; });
    return write(key, addresses);
}

}
