/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Base64.h>
#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/LexicalPath.h>
#include <AK/Memory.h>
#include <AK/QuickSort.h>
#include <AK/Random.h>
#include <AK/ScopeGuard.h>
#include <LibCore/Directory.h>
#include <LibCore/File.h>
#include <LibCore/System.h>
#include <LibCrypto/Cipher/AESGCM.h>
#include <LibCrypto/Hash/Hash.h>
#include <LibCrypto/PK/EC.h>
#include <LibFileSystem/FileSystem.h>
#include <LibWebView/PasskeyStore.h>
#include <LibWebView/SystemKeystore.h>
#include <LibWebView/Utilities.h>

namespace WebView {

static constexpr u32 PASSKEY_STORE_VERSION = 1;
static constexpr size_t credential_id_size = 32;
static constexpr size_t key_size = 32;

// https://w3c.github.io/webauthn/#authdata-flags
static constexpr u8 flag_user_present = 1 << 0;
static constexpr u8 flag_user_verified = 1 << 2;
static constexpr u8 flag_attested_credential_data = 1 << 6;

// A minimal CBOR encoder, for the few structures WebAuthn wants: https://www.rfc-editor.org/rfc/rfc8949
class CBORWriter {
public:
    void unsigned_integer(u64 value) { head(0, value); }
    void negative_integer(i64 value) { head(1, static_cast<u64>(-1 - value)); }
    void integer(i64 value)
    {
        if (value < 0)
            negative_integer(value);
        else
            unsigned_integer(static_cast<u64>(value));
    }
    void bytes(ReadonlyBytes value)
    {
        head(2, value.size());
        m_buffer.append(value);
    }
    void text(StringView value)
    {
        head(3, value.length());
        m_buffer.append(value.bytes());
    }
    void map(size_t entries) { head(5, entries); }

    ByteBuffer take() { return move(m_buffer); }

private:
    void head(u8 major_type, u64 value)
    {
        auto type = static_cast<u8>(major_type << 5);
        if (value < 24) {
            m_buffer.append(static_cast<u8>(type | value));
        } else if (value <= 0xff) {
            m_buffer.append(static_cast<u8>(type | 24));
            m_buffer.append(static_cast<u8>(value));
        } else if (value <= 0xffff) {
            m_buffer.append(static_cast<u8>(type | 25));
            append_big_endian(value, 2);
        } else {
            m_buffer.append(static_cast<u8>(type | 26));
            append_big_endian(value, 4);
        }
    }

    void append_big_endian(u64 value, size_t size)
    {
        for (size_t i = size; i > 0; --i)
            m_buffer.append(static_cast<u8>(value >> ((i - 1) * 8)));
    }

    ByteBuffer m_buffer;
};

static ByteBuffer sha256(ReadonlyBytes data)
{
    auto digest = Crypto::Hash::digest(Crypto::Hash::HashKind::SHA256, data);
    return MUST(ByteBuffer::copy(digest.bytes()));
}

// https://w3c.github.io/webauthn/#sctn-encoded-credPubKey-examples
static ByteBuffer cose_es256_public_key(ReadonlyBytes x, ReadonlyBytes y)
{
    CBORWriter writer;
    writer.map(5);
    writer.integer(1); // kty
    writer.integer(2); // EC2
    writer.integer(3); // alg
    writer.integer(PasskeyStore::es256_algorithm);
    writer.integer(-1); // crv
    writer.integer(1);  // P-256
    writer.integer(-2); // x
    writer.bytes(x);
    writer.integer(-3); // y
    writer.bytes(y);
    return writer.take();
}

static ByteBuffer subject_public_key_info(ReadonlyBytes x, ReadonlyBytes y)
{
    // SEQUENCE { SEQUENCE { id-ecPublicKey, prime256v1 }, BIT STRING { uncompressed point } }
    static constexpr u8 prefix[] = {
        0x30, 0x59, 0x30, 0x13, 0x06, 0x07, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x02, 0x01, 0x06, 0x08, 0x2a,
        0x86, 0x48, 0xce, 0x3d, 0x03, 0x01, 0x07, 0x03, 0x42, 0x00, 0x04
    };
    ByteBuffer spki;
    spki.append(prefix, sizeof(prefix));
    spki.append(x);
    spki.append(y);
    return spki;
}

static constexpr auto keystore_secret_name = "passkeys"sv;
static constexpr auto keystore_label = "Dumango Browser: Schlüssel der Passkeys"sv;

static ErrorOr<ByteBuffer> random_key()
{
    auto key = TRY(ByteBuffer::create_uninitialized(key_size));
    fill_with_random(key.bytes());
    return key;
}

static ErrorOr<void> write_key_file(ByteString const& directory, ByteString const& path, ReadonlyBytes key)
{
    TRY(Core::Directory::create(LexicalPath { directory }, Core::Directory::CreateDirectories::Yes, 0700));
    auto file = TRY(Core::File::open(path, Core::File::OpenMode::Write | Core::File::OpenMode::Truncate));
    TRY(Core::System::fchmod(file->fd(), 0600));
    TRY(file->write_until_depleted(key));
    return {};
}

ErrorOr<PasskeyStore> PasskeyStore::create(ByteString directory, UseSystemKeystore use_system_keystore)
{
    if (directory.is_empty())
        return PasskeyStore { {}, TRY(random_key()) };

    auto key_path = LexicalPath::join(directory, "Passkeys.key"sv).string();
    Optional<ByteBuffer> key;
    bool key_is_in_system_keystore = false;

    // 1. The key the system keystore keeps for the profile.
    if (use_system_keystore == UseSystemKeystore::Yes) {
        if (auto stored = SystemKeystore::load_secret(keystore_secret_name, directory); !stored.is_error() && stored.value().has_value() && stored.value()->size() == key_size) {
            key = stored.release_value();
            key_is_in_system_keystore = true;
        }
    }

    // 2. A key file, from a browser that kept the key there, or from a system without keystore.
    if (!key.has_value() && FileSystem::exists(key_path)) {
        auto file = TRY(Core::File::open(key_path, Core::File::OpenMode::Read));
        if (auto contents = TRY(file->read_until_eof()); contents.size() == key_size)
            key = move(contents);
    }

    // 3. A new key.
    bool key_is_new = !key.has_value();
    if (key_is_new)
        key = TRY(random_key());

    // The key moves into the system keystore where there is one, and its file goes. Without one, it stays in the file.
    if (!key_is_in_system_keystore && use_system_keystore == UseSystemKeystore::Yes) {
        if (auto stored = SystemKeystore::store_secret(keystore_secret_name, directory, keystore_label, *key); !stored.is_error()) {
            key_is_in_system_keystore = true;
            if (FileSystem::exists(key_path)) {
                // NB: The file is overwritten before it goes, so the key does not linger on the disk.
                auto zeros = TRY(ByteBuffer::create_zeroed(key_size));
                if (auto file = Core::File::open(key_path, Core::File::OpenMode::Write); !file.is_error())
                    (void)file.value()->write_until_depleted(zeros);
                (void)FileSystem::remove(key_path, FileSystem::RecursionMode::Disallowed);
            }
        } else {
            dbgln("Unable to keep the passkey key in the system keystore: {}", stored.error());
        }
    }
    if (!key_is_in_system_keystore && key_is_new)
        TRY(write_key_file(directory, key_path, *key));

    PasskeyStore store { move(directory), key.release_value() };
    store.m_key_is_in_system_keystore = key_is_in_system_keystore;
    store.load();
    return store;
}

PasskeyStore::PasskeyStore(ByteString directory, ByteBuffer key)
    : m_directory(move(directory))
    , m_key(move(key))
{
}

// https://w3c.github.io/webauthn/#sctn-authenticator-data
ByteBuffer PasskeyStore::authenticator_data(StringView rp_id, u8 flags, ReadonlyBytes attested_credential_data)
{
    ByteBuffer data;
    auto rp_id_hash = sha256(rp_id.bytes());
    data.append(rp_id_hash);
    data.append(flags);
    // NB: The signature counter stays 0, as for other passkeys that can move between devices.
    data.append("\0\0\0\0", 4);
    data.append(attested_credential_data);
    return data;
}

ErrorOr<PasskeyStore::Registration> PasskeyStore::make_credential(String rp_id, ByteBuffer user_handle, String user_name, String user_display_name, ReadonlyBytes client_data_hash)
{
    auto key_pair = TRY(Crypto::PK::ecdsa_p256_generate_key_pair());

    Passkey passkey;
    passkey.credential_id = TRY(ByteBuffer::create_uninitialized(credential_id_size));
    fill_with_random(passkey.credential_id.bytes());
    passkey.rp_id = rp_id;
    passkey.user_handle = user_handle;
    passkey.user_name = move(user_name);
    passkey.user_display_name = move(user_display_name);
    passkey.sealed_private_key = TRY(Crypto::Cipher::aes_256_gcm_seal(m_key, key_pair.private_key_der));
    passkey.created_at = UnixDateTime::now();

    // https://w3c.github.io/webauthn/#sctn-attested-credential-data
    ByteBuffer attested_credential_data;
    attested_credential_data.append(Array<u8, 16> {}.span()); // AAGUID, all zero as for an authenticator without attestation.
    attested_credential_data.append(static_cast<u8>(credential_id_size >> 8));
    attested_credential_data.append(static_cast<u8>(credential_id_size & 0xff));
    attested_credential_data.append(passkey.credential_id);
    auto public_key = cose_es256_public_key(key_pair.x, key_pair.y);
    attested_credential_data.append(public_key);

    Registration registration;
    registration.credential_id = passkey.credential_id;
    registration.authenticator_data = authenticator_data(rp_id, flag_user_present | flag_user_verified | flag_attested_credential_data, attested_credential_data);
    registration.public_key_spki = subject_public_key_info(key_pair.x, key_pair.y);

    // https://w3c.github.io/webauthn/#sctn-none-attestation
    CBORWriter attestation;
    attestation.map(3);
    attestation.text("fmt"sv);
    attestation.text("none"sv);
    attestation.text("attStmt"sv);
    attestation.map(0);
    attestation.text("authData"sv);
    attestation.bytes(registration.authenticator_data);
    registration.attestation_object = attestation.take();

    // NB: client_data_hash is not signed: an attestation of the format "none" has no signature.
    (void)client_data_hash;

    m_passkeys.remove_all_matching([&](auto const& existing) { return existing.rp_id == rp_id && existing.user_handle == user_handle; });
    m_passkeys.append(move(passkey));
    persist();
    return registration;
}

ErrorOr<PasskeyStore::Assertion> PasskeyStore::get_assertion(ReadonlyBytes credential_id, StringView rp_id, ReadonlyBytes client_data_hash)
{
    auto index = m_passkeys.find_first_index_if([&](auto const& passkey) { return passkey.credential_id.bytes() == credential_id && passkey.rp_id == rp_id; });
    if (!index.has_value())
        return Error::from_string_literal("No such passkey");
    auto& passkey = m_passkeys[*index];

    auto private_key = TRY(Crypto::Cipher::aes_256_gcm_open(m_key, passkey.sealed_private_key));
    ScopeGuard forget_private_key = [&] { secure_zero(private_key.data(), private_key.size()); };

    Assertion assertion;
    assertion.credential_id = passkey.credential_id;
    assertion.authenticator_data = authenticator_data(rp_id, flag_user_present | flag_user_verified);
    assertion.user_handle = passkey.user_handle;

    // https://w3c.github.io/webauthn/#fig-signature
    ByteBuffer signed_data;
    signed_data.append(assertion.authenticator_data);
    signed_data.append(client_data_hash);
    assertion.signature = TRY(Crypto::PK::ecdsa_p256_sign(private_key, signed_data));

    passkey.last_used_at = UnixDateTime::now();
    persist();
    return assertion;
}

Vector<Passkey const*> PasskeyStore::passkeys_for(StringView rp_id, Vector<ByteBuffer> const& allowed_credential_ids) const
{
    Vector<Passkey const*> passkeys;
    for (auto const& passkey : m_passkeys) {
        if (passkey.rp_id != rp_id)
            continue;
        if (!allowed_credential_ids.is_empty() && !allowed_credential_ids.contains_slow(passkey.credential_id))
            continue;
        passkeys.append(&passkey);
    }

    quick_sort(passkeys, [](auto const* a, auto const* b) {
        return a->last_used_at.value_or(a->created_at) > b->last_used_at.value_or(b->created_at);
    });
    return passkeys;
}

bool PasskeyStore::remove(ReadonlyBytes credential_id)
{
    if (!m_passkeys.remove_first_matching([&](auto const& passkey) { return passkey.credential_id.bytes() == credential_id; }))
        return false;
    persist();
    return true;
}

void PasskeyStore::load()
{
    if (m_directory.is_empty())
        return;

    auto json = read_json_file(LexicalPath::join(m_directory, "Passkeys.json"sv).string());
    if (json.is_error())
        return;
    auto passkeys = json.value().get_array("passkeys"sv);
    if (!passkeys.has_value())
        return;

    passkeys->for_each([&](JsonValue const& value) {
        if (!value.is_object())
            return;
        auto const& object = value.as_object();

        auto decode = [&](StringView key) -> Optional<ByteBuffer> {
            auto string = object.get_string(key);
            if (!string.has_value())
                return {};
            auto bytes = decode_base64url(*string);
            if (bytes.is_error())
                return {};
            return bytes.release_value();
        };

        auto credential_id = decode("credentialId"sv);
        auto user_handle = decode("userHandle"sv);
        auto sealed_private_key = decode("privateKey"sv);
        auto rp_id = object.get_string("rpId"sv);
        if (!credential_id.has_value() || !user_handle.has_value() || !sealed_private_key.has_value() || !rp_id.has_value())
            return;

        Passkey passkey;
        passkey.credential_id = credential_id.release_value();
        passkey.rp_id = *rp_id;
        passkey.user_handle = user_handle.release_value();
        passkey.user_name = object.get_string("userName"sv).value_or(String {});
        passkey.user_display_name = object.get_string("userDisplayName"sv).value_or(String {});
        passkey.sealed_private_key = sealed_private_key.release_value();
        passkey.created_at = UnixDateTime::from_milliseconds_since_epoch(object.get_i64("createdAt"sv).value_or(0));
        if (auto last_used_at = object.get_i64("lastUsedAt"sv); last_used_at.has_value())
            passkey.last_used_at = UnixDateTime::from_milliseconds_since_epoch(*last_used_at);
        m_passkeys.append(move(passkey));
    });
}

void PasskeyStore::persist() const
{
    if (m_directory.is_empty())
        return;

    JsonArray passkeys;
    for (auto const& passkey : m_passkeys) {
        JsonObject object;
        object.set("credentialId"sv, MUST(encode_base64url(passkey.credential_id, AK::OmitPadding::Yes)));
        object.set("rpId"sv, passkey.rp_id);
        object.set("userHandle"sv, MUST(encode_base64url(passkey.user_handle, AK::OmitPadding::Yes)));
        object.set("userName"sv, passkey.user_name);
        object.set("userDisplayName"sv, passkey.user_display_name);
        object.set("privateKey"sv, MUST(encode_base64url(passkey.sealed_private_key, AK::OmitPadding::Yes)));
        object.set("createdAt"sv, passkey.created_at.milliseconds_since_epoch());
        if (passkey.last_used_at.has_value())
            object.set("lastUsedAt"sv, passkey.last_used_at->milliseconds_since_epoch());
        passkeys.must_append(move(object));
    }

    JsonObject json;
    json.set("version"sv, PASSKEY_STORE_VERSION);
    json.set("passkeys"sv, move(passkeys));

    if (auto result = write_json_file(LexicalPath::join(m_directory, "Passkeys.json"sv).string(), json); result.is_error())
        warnln("Unable to save the passkeys: {}", result.error());
}

}
