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
#include <LibCrypto/Cipher/AESGCM.h>
#include <LibCrypto/KDF/Argon2.h>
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

}
