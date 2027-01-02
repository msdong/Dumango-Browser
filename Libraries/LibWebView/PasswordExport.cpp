/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Base64.h>
#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/JsonParser.h>
#include <AK/Memory.h>
#include <AK/Random.h>
#include <AK/ScopeGuard.h>
#include <AK/StringBuilder.h>
#include <AK/Utf8View.h>
#include <AK/Vector.h>
#include <LibCrypto/Authentication/HMAC.h>
#include <LibCrypto/Cipher/AESCBC.h>
#include <LibCrypto/Cipher/AESGCM.h>
#include <LibCrypto/Hash/Hash.h>
#include <LibCrypto/KDF/Argon2.h>
#include <LibCrypto/KDF/PBKDF2.h>
#include <LibURL/Parser.h>
#include <LibWebView/PasswordExport.h>

namespace WebView {

static constexpr auto format_name = "dumango-passwords"sv;
static constexpr size_t key_size = 32;
static constexpr size_t salt_size = 16;
// NB: A file is not opened with more than this, which keeps a damaged or hostile one from taking all memory.
static constexpr size_t maximum_file_size = 64 * MiB;

static ErrorOr<ByteBuffer> derive_key(StringView password, ReadonlyBytes salt)
{
    // NB: The parameters are RFC 9106's second recommendation, as the master password's.
    return Crypto::KDF::argon2id(password.bytes(), salt, {}, key_size);
}

ErrorOr<ByteBuffer> encrypt_password_export(ReadonlySpan<ImportedLogin> logins, StringView password)
{
    if (password.length() < minimum_password_export_password_length)
        return Error::from_string_literal("The password of the file is too short");

    JsonArray entries;
    for (auto const& login : logins) {
        JsonObject entry;
        entry.set("url"sv, login.origin);
        entry.set("username"sv, login.username);
        entry.set("password"sv, login.password);
        TRY(entries.append(move(entry)));
    }
    auto plaintext = entries.serialized().to_byte_string();

    auto salt = TRY(ByteBuffer::create_uninitialized(salt_size));
    fill_with_random(salt.bytes());
    auto key = TRY(derive_key(password, salt));
    auto sealed = Crypto::Cipher::aes_256_gcm_seal(key, plaintext.bytes());
    secure_zero(key.data(), key.size());
    auto data = TRY(sealed);

    JsonObject file;
    file.set("format"sv, format_name);
    file.set("version"sv, 1);
    file.set("kdf"sv, "argon2id"sv);
    file.set("cipher"sv, "aes-256-gcm"sv);
    file.set("salt"sv, TRY(encode_base64url(salt, AK::OmitPadding::Yes)));
    file.set("data"sv, TRY(encode_base64url(data, AK::OmitPadding::Yes)));
    auto serialized = file.serialized();
    return ByteBuffer::copy(serialized.bytes());
}

ErrorOr<Vector<ImportedLogin>, PasswordExportError> decrypt_password_export(ReadonlyBytes contents, StringView password)
{
    if (contents.size() > maximum_file_size)
        return PasswordExportError::NotAnExport;
    auto json = JsonValue::from_string(StringView { contents });
    if (json.is_error() || !json.value().is_object())
        return PasswordExportError::NotAnExport;
    auto const& file = json.value().as_object();
    if (file.get_string("format"sv) != format_name || file.get_integer<i64>("version"sv) != 1
        || file.get_string("kdf"sv) != "argon2id"sv || file.get_string("cipher"sv) != "aes-256-gcm"sv)
        return PasswordExportError::NotAnExport;

    auto salt_text = file.get_string("salt"sv);
    auto data_text = file.get_string("data"sv);
    if (!salt_text.has_value() || !data_text.has_value())
        return PasswordExportError::NotAnExport;
    auto salt = decode_base64url(salt_text->bytes_as_string_view());
    auto data = decode_base64url(data_text->bytes_as_string_view());
    if (salt.is_error() || data.is_error() || salt.value().size() != salt_size)
        return PasswordExportError::NotAnExport;

    auto key = derive_key(password, salt.value());
    if (key.is_error())
        return PasswordExportError::WrongPassword;
    auto plaintext = Crypto::Cipher::aes_256_gcm_open(key.value(), data.value());
    secure_zero(key.value().data(), key.value().size());
    // NB: The cipher's tag tells a wrong password from the right one; a changed file fails the same way.
    if (plaintext.is_error())
        return PasswordExportError::WrongPassword;

    ScopeGuard forget_plaintext = [&] { secure_zero(plaintext.value().data(), plaintext.value().size()); };
    auto entries = JsonValue::from_string(StringView { plaintext.value().bytes() });
    if (entries.is_error() || !entries.value().is_array())
        return PasswordExportError::NotAnExport;

    Vector<ImportedLogin> logins;
    for (auto const& entry : entries.value().as_array().values()) {
        if (!entry.is_object())
            continue;
        auto url = entry.as_object().get_string("url"sv);
        auto username = entry.as_object().get_string("username"sv);
        auto login_password = entry.as_object().get_string("password"sv);
        if (!url.has_value() || !username.has_value() || !login_password.has_value() || login_password->is_empty())
            continue;
        logins.append({ *url, *username, *login_password });
    }
    return logins;
}

// https://bitwarden.com/help/encrypted-export/
namespace Bitwarden {

// Bitwarden's defaults for Argon2id, its memory in MiB.
static constexpr u32 argon2_iterations = 3;
static constexpr u32 argon2_memory_mib = 64;
static constexpr u32 argon2_parallelism = 4;

struct Keys {
    ByteBuffer encryption;
    ByteBuffer authentication;

    ~Keys()
    {
        secure_zero(encryption.data(), encryption.size());
        secure_zero(authentication.data(), authentication.size());
    }
};

// https://www.rfc-editor.org/rfc/rfc5869#section-2.3, for one block of output.
static ErrorOr<ByteBuffer> hkdf_expand(ReadonlyBytes key, StringView info)
{
    auto input = TRY(ByteBuffer::copy(info.bytes()));
    TRY(input.try_append(static_cast<u8>(1)));
    auto block = TRY(Crypto::Authentication::hmac(Crypto::Hash::HashKind::SHA256, key, input));
    auto output = TRY(ByteBuffer::copy(block.bytes()));
    secure_zero(block.data.data(), block.data.size());
    return output;
}

static ErrorOr<Keys> derive_keys(StringView password, StringView salt, i64 kdf_type, u32 iterations, u32 memory_mib, u32 parallelism)
{
    // NB: Bitwarden takes the salt as the base64 text in the file, not the bytes it encodes.
    ByteBuffer key;
    if (kdf_type == 0) {
        key = TRY(Crypto::KDF::pbkdf2_hmac_sha256(password.bytes(), salt.bytes(), iterations, key_size));
    } else {
        // NB: For Argon2id, Bitwarden hashes the salt first.
        auto salt_hash = Crypto::Hash::digest(Crypto::Hash::HashKind::SHA256, salt.bytes());
        Crypto::KDF::Argon2Parameters parameters { .passes = iterations, .lanes = parallelism, .memory_kib = memory_mib * 1024 };
        key = TRY(Crypto::KDF::argon2id(password.bytes(), salt_hash.bytes(), parameters, key_size));
    }
    ScopeGuard forget_key = [&] { secure_zero(key.data(), key.size()); };
    return Keys { TRY(hkdf_expand(key, "enc"sv)), TRY(hkdf_expand(key, "mac"sv)) };
}

// An "EncString" of type 2: the IV, the ciphertext and its MAC, each in base64.
static ErrorOr<String> encrypt(Keys const& keys, ReadonlyBytes plaintext)
{
    Array<u8, 16> iv;
    fill_with_random(iv);
    auto ciphertext = TRY(Crypto::Cipher::aes_cbc_encrypt(keys.encryption, iv, plaintext));
    auto authenticated = TRY(ByteBuffer::copy(iv));
    TRY(authenticated.try_append(ciphertext.bytes()));
    auto mac = TRY(Crypto::Authentication::hmac(Crypto::Hash::HashKind::SHA256, keys.authentication, authenticated));
    return String::formatted("2.{}|{}|{}", TRY(encode_base64(iv)), TRY(encode_base64(ciphertext)), TRY(encode_base64(mac.bytes())));
}

static bool equal_in_constant_time(ReadonlyBytes a, ReadonlyBytes b)
{
    if (a.size() != b.size())
        return false;
    u8 difference = 0;
    for (size_t i = 0; i < a.size(); ++i)
        difference |= a[i] ^ b[i];
    return difference == 0;
}

static Optional<ByteBuffer> decrypt(Keys const& keys, StringView text)
{
    if (!text.starts_with("2."sv))
        return {};
    auto parts = text.substring_view(2).split_view('|', SplitBehavior::KeepEmpty);
    if (parts.size() != 3)
        return {};
    auto iv = decode_base64(parts[0]);
    auto ciphertext = decode_base64(parts[1]);
    auto mac = decode_base64(parts[2]);
    if (iv.is_error() || ciphertext.is_error() || mac.is_error() || iv.value().size() != 16)
        return {};
    auto authenticated = ByteBuffer::copy(iv.value());
    if (authenticated.is_error() || authenticated.value().try_append(ciphertext.value().bytes()).is_error())
        return {};
    auto expected = Crypto::Authentication::hmac(Crypto::Hash::HashKind::SHA256, keys.authentication, authenticated.value());
    if (expected.is_error() || !equal_in_constant_time(expected.value().bytes(), mac.value()))
        return {};
    auto plaintext = Crypto::Cipher::aes_cbc_decrypt(keys.encryption, iv.value(), ciphertext.value());
    if (plaintext.is_error())
        return {};
    return plaintext.release_value();
}

}

ErrorOr<ByteBuffer> encrypt_bitwarden_export(ReadonlySpan<ImportedLogin> logins, StringView password)
{
    if (password.length() < minimum_password_export_password_length)
        return Error::from_string_literal("The password of the file is too short");

    JsonArray items;
    for (auto const& login : logins) {
        auto url = URL::Parser::basic_parse(login.origin);
        JsonObject uri;
        uri.set("match"sv, JsonValue {});
        uri.set("uri"sv, login.origin);
        JsonArray uris;
        TRY(uris.append(move(uri)));
        JsonObject login_object;
        login_object.set("uris"sv, move(uris));
        login_object.set("username"sv, login.username);
        login_object.set("password"sv, login.password);
        login_object.set("totp"sv, JsonValue {});
        JsonObject item;
        item.set("id"sv, generate_random_uuid());
        item.set("organizationId"sv, JsonValue {});
        item.set("folderId"sv, JsonValue {});
        item.set("type"sv, 1);
        item.set("reprompt"sv, 0);
        item.set("name"sv, url.has_value() ? MUST(String::from_utf8(url->serialized_host())) : login.origin);
        item.set("notes"sv, JsonValue {});
        item.set("favorite"sv, false);
        item.set("login"sv, move(login_object));
        item.set("collectionIds"sv, JsonValue {});
        TRY(items.append(move(item)));
    }
    JsonObject plain;
    plain.set("encrypted"sv, false);
    plain.set("folders"sv, JsonArray {});
    plain.set("items"sv, move(items));
    auto plaintext = plain.serialized().to_byte_string();
    ScopeGuard forget_plaintext = [&] { secure_zero(const_cast<char*>(plaintext.characters()), plaintext.length()); };

    Array<u8, 16> salt_bytes;
    fill_with_random(salt_bytes);
    auto salt = TRY(encode_base64(salt_bytes));
    auto keys = TRY(Bitwarden::derive_keys(password, salt, 1, Bitwarden::argon2_iterations, Bitwarden::argon2_memory_mib, Bitwarden::argon2_parallelism));

    JsonObject file;
    file.set("encrypted"sv, true);
    file.set("passwordProtected"sv, true);
    file.set("salt"sv, salt);
    file.set("kdfType"sv, 1);
    file.set("kdfIterations"sv, Bitwarden::argon2_iterations);
    file.set("kdfMemory"sv, Bitwarden::argon2_memory_mib);
    file.set("kdfParallelism"sv, Bitwarden::argon2_parallelism);
    auto validation = generate_random_uuid();
    file.set("encKeyValidation_DO_NOT_EDIT"sv, TRY(Bitwarden::encrypt(keys, validation.bytes())));
    file.set("data"sv, TRY(Bitwarden::encrypt(keys, plaintext.bytes())));
    auto serialized = file.serialized();
    return ByteBuffer::copy(serialized.bytes());
}

bool is_bitwarden_export(ReadonlyBytes contents)
{
    if (contents.size() > maximum_file_size)
        return false;
    auto json = JsonValue::from_string(StringView { contents });
    return !json.is_error() && json.value().is_object() && json.value().as_object().get_bool("encrypted"sv) == true
        && json.value().as_object().get_bool("passwordProtected"sv) == true;
}

ErrorOr<Vector<ImportedLogin>, PasswordExportError> decrypt_bitwarden_export(ReadonlyBytes contents, StringView password)
{
    if (!is_bitwarden_export(contents))
        return PasswordExportError::NotAnExport;
    auto json = MUST(JsonValue::from_string(StringView { contents }));
    auto const& file = json.as_object();
    auto salt = file.get_string("salt"sv);
    auto kdf_type = file.get_integer<i64>("kdfType"sv);
    auto iterations = file.get_integer<u32>("kdfIterations"sv);
    auto validation = file.get_string("encKeyValidation_DO_NOT_EDIT"sv);
    auto data = file.get_string("data"sv);
    if (!salt.has_value() || !kdf_type.has_value() || !iterations.has_value() || !validation.has_value() || !data.has_value())
        return PasswordExportError::NotAnExport;
    u32 memory_mib = 0;
    u32 parallelism = 0;
    // NB: A file asking for more than a strong export would is not opened, so that a hostile one cannot take all memory
    //     or keep the browser busy.
    if (*kdf_type == 0) {
        if (*iterations < 5000 || *iterations > 5'000'000)
            return PasswordExportError::NotAnExport;
    } else if (*kdf_type == 1) {
        memory_mib = file.get_integer<u32>("kdfMemory"sv).value_or(0);
        parallelism = file.get_integer<u32>("kdfParallelism"sv).value_or(0);
        if (*iterations < 1 || *iterations > 20 || memory_mib < 16 || memory_mib > 1024 || parallelism < 1 || parallelism > 16)
            return PasswordExportError::NotAnExport;
    } else {
        return PasswordExportError::NotAnExport;
    }

    auto keys = Bitwarden::derive_keys(password, *salt, *kdf_type, *iterations, memory_mib, parallelism);
    if (keys.is_error())
        return PasswordExportError::WrongPassword;
    if (!Bitwarden::decrypt(keys.value(), *validation).has_value())
        return PasswordExportError::WrongPassword;
    auto plaintext = Bitwarden::decrypt(keys.value(), *data);
    if (!plaintext.has_value())
        return PasswordExportError::NotAnExport;
    ScopeGuard forget_plaintext = [&] { secure_zero(plaintext->data(), plaintext->size()); };

    auto vault = JsonValue::from_string(StringView { plaintext->bytes() });
    if (vault.is_error() || !vault.value().is_object())
        return PasswordExportError::NotAnExport;
    auto items = vault.value().as_object().get_array("items"sv);
    if (!items.has_value())
        return PasswordExportError::NotAnExport;

    Vector<ImportedLogin> logins;
    for (auto const& item : items->values()) {
        if (!item.is_object() || item.as_object().get_integer<i64>("type"sv) != 1)
            continue;
        auto login = item.as_object().get_object("login"sv);
        if (!login.has_value())
            continue;
        auto login_password = login->get_string("password"sv);
        auto uris = login->get_array("uris"sv);
        if (!login_password.has_value() || login_password->is_empty() || !uris.has_value())
            continue;
        auto username = login->get_string("username"sv).value_or({});
        // NB: A login for several addresses is kept for each website among them.
        for (auto const& uri : uris->values()) {
            if (!uri.is_object())
                continue;
            auto address = uri.as_object().get_string("uri"sv);
            if (!address.has_value())
                continue;
            auto url = URL::Parser::basic_parse(*address);
            if (!url.has_value() || !url->scheme().is_one_of("http"sv, "https"sv))
                continue;
            logins.append({ url->origin().serialize(), username, *login_password });
        }
    }
    return logins;
}

// Whether a spreadsheet passes over the character, or shows nothing for it, in front of a formula.
static bool is_blank_in_a_spreadsheet(u32 code_point)
{
    return code_point <= 0x20 || (code_point >= 0x7f && code_point <= 0xa0) || code_point == 0xad || code_point == 0x1680 || code_point == 0x180e
        || (code_point >= 0x2000 && code_point <= 0x200f) || (code_point >= 0x2028 && code_point <= 0x202f) || (code_point >= 0x205f && code_point <= 0x206f)
        || code_point == 0x3000 || code_point == 0xfeff;
}

static bool starts_a_formula(ReadonlySpan<u32> cell, bool may_start_with_quotes)
{
    for (auto code_point : cell) {
        if (is_blank_in_a_spreadsheet(code_point) || (may_start_with_quotes && code_point == '"'))
            continue;
        // NB: Spreadsheets for East Asian languages take the full-width forms for the same characters.
        return first_is_one_of(code_point, U'=', U'+', U'-', U'@', U'\uff1d', U'\uff0b', U'\uff0d', U'\uff20');
    }
    return false;
}

// A field that a spreadsheet would take for a formula gets an apostrophe first, so that opening the file runs nothing.
// Where the semicolon separates lists, as in German, spreadsheets split the file there instead of at the commas, and no
// longer see the quotes around the field. What follows a separator inside a field is then a cell of its own.
static void append_csv_field(StringBuilder& builder, StringView field)
{
    Vector<u32> code_points;
    for (auto code_point : Utf8View { field })
        code_points.append(code_point);

    builder.append('"');
    for (size_t i = 0; i < code_points.size(); ++i) {
        auto code_point = code_points[i];
        bool needs_guard = false;
        if (i == 0)
            needs_guard = first_is_one_of(code_point, U'\t', U'\r', U'\n') || starts_a_formula(code_points, false);
        else if (first_is_one_of(code_points[i - 1], U';', U'\t', U'\r', U'\n'))
            needs_guard = starts_a_formula(code_points.span().slice(i), true);
        if (needs_guard)
            builder.append('\'');
        if (code_point == '"')
            builder.append('"');
        builder.append_code_point(code_point);
    }
    builder.append('"');
}

ByteBuffer password_export_csv(ReadonlySpan<ImportedLogin> logins)
{
    StringBuilder builder;
    builder.append("name,url,username,password\r\n"sv);
    for (auto const& login : logins) {
        auto url = URL::Parser::basic_parse(login.origin);
        append_csv_field(builder, url.has_value() ? url->serialized_host().to_byte_string() : login.origin.to_byte_string());
        builder.append(',');
        append_csv_field(builder, login.origin);
        builder.append(',');
        append_csv_field(builder, login.username);
        builder.append(',');
        append_csv_field(builder, login.password);
        builder.append("\r\n"sv);
    }
    return MUST(builder.to_byte_buffer());
}

}
