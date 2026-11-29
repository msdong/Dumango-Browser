/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Base64.h>
#include <AK/JsonObject.h>
#include <AK/LexicalPath.h>
#include <AK/Memory.h>
#include <AK/Random.h>
#include <LibCore/Directory.h>
#include <LibCore/File.h>
#include <LibCore/System.h>
#include <LibCrypto/Cipher/AESGCM.h>
#include <LibCrypto/KDF/Argon2.h>
#include <LibFileSystem/FileSystem.h>
#include <LibWebView/ProfileKey.h>
#include <LibWebView/SystemKeystore.h>
#include <LibWebView/Utilities.h>

#if defined(AK_OS_WINDOWS)
#    include <AK/Windows.h>
#else
#    include <sys/mman.h>
#endif

namespace WebView {

static constexpr size_t key_size = 32;
static constexpr size_t salt_size = 16;
// A key sealed with AES-256-GCM: the nonce, the key and the tag.
static constexpr size_t sealed_key_size = 12 + key_size + 16;
static constexpr auto verifier_plaintext = "Dumango Browser"sv;

// A key in memory stays out of the swap space, so that it never reaches the disk, and is overwritten once it goes.
static void pin_in_memory(Optional<ByteBuffer> const& key)
{
    if (!key.has_value() || key->is_empty())
        return;
#if defined(AK_OS_WINDOWS)
    VirtualLock(const_cast<u8*>(key->data()), key->size());
#else
    (void)mlock(key->data(), key->size());
#endif
}

static void forget(Optional<ByteBuffer>& key)
{
    if (key.has_value()) {
        secure_zero(key->data(), key->size());
#if defined(AK_OS_WINDOWS)
        VirtualUnlock(key->data(), key->size());
#else
        (void)munlock(key->data(), key->size());
#endif
    }
    key.clear();
}

static ErrorOr<ByteBuffer> random_bytes(size_t size)
{
    auto bytes = TRY(ByteBuffer::create_uninitialized(size));
    fill_with_random(bytes.bytes());
    return bytes;
}

static ByteString master_password_path(ByteString const& directory)
{
    return LexicalPath::join(directory, "MasterPassword.json"sv).string();
}

MasterPassword::MasterPassword(ByteString directory)
    : m_directory(move(directory))
{
}

MasterPassword::~MasterPassword()
{
    forget(m_key);
}

MasterPassword MasterPassword::load(ByteString directory)
{
    MasterPassword master_password { move(directory) };
    if (master_password.m_directory.is_empty())
        return master_password;

    auto json = read_json_file(master_password_path(master_password.m_directory));
    if (json.is_error())
        return master_password;

    auto decode = [&](StringView key) -> Optional<ByteBuffer> {
        auto value = json.value().get_string(key);
        if (!value.has_value())
            return {};
        auto bytes = decode_base64url(*value);
        if (bytes.is_error())
            return {};
        return bytes.release_value();
    };
    auto salt = decode("salt"sv);
    auto verifier = decode("verifier"sv);
    if (!salt.has_value() || !verifier.has_value())
        return master_password;

    master_password.m_salt = salt.release_value();
    master_password.m_verifier = verifier.release_value();
    return master_password;
}

// NB: The parameters are RFC 9106's second recommendation. They are kept with the salt, so that stronger ones can follow.
ErrorOr<ByteBuffer> MasterPassword::derive(StringView password, ReadonlyBytes salt) const
{
    return Crypto::KDF::argon2id(password.bytes(), salt, {}, key_size);
}

ErrorOr<bool> MasterPassword::unlock(StringView password)
{
    if (!is_set())
        return false;

    auto key = TRY(derive(password, m_salt));
    auto verifier = Crypto::Cipher::aes_256_gcm_open(key, m_verifier);
    if (verifier.is_error() || verifier.value().bytes() != verifier_plaintext.bytes()) {
        secure_zero(key.data(), key.size());
        return false;
    }

    forget(m_key);
    m_key = move(key);
    pin_in_memory(m_key);
    return true;
}

ErrorOr<bool> MasterPassword::unlock_with_key(ReadonlyBytes candidate)
{
    if (!is_set())
        return false;
    auto verifier = Crypto::Cipher::aes_256_gcm_open(candidate, m_verifier);
    if (verifier.is_error() || verifier.value().bytes() != verifier_plaintext.bytes())
        return false;

    forget(m_key);
    m_key = TRY(ByteBuffer::copy(candidate));
    pin_in_memory(m_key);
    return true;
}

void MasterPassword::lock()
{
    forget(m_key);
}

ErrorOr<void> MasterPassword::set(StringView password)
{
    if (password.length() < minimum_length)
        return Error::from_string_literal("The master password is too short");

    auto salt = TRY(random_bytes(salt_size));
    auto key = TRY(derive(password, salt));
    auto verifier = TRY(Crypto::Cipher::aes_256_gcm_seal(key, verifier_plaintext.bytes()));

    if (!m_directory.is_empty()) {
        JsonObject json;
        json.set("version"sv, 1);
        json.set("kdf"sv, "argon2id"sv);
        json.set("salt"sv, MUST(encode_base64url(salt, AK::OmitPadding::Yes)));
        json.set("verifier"sv, MUST(encode_base64url(verifier, AK::OmitPadding::Yes)));
        TRY(Core::Directory::create(LexicalPath { m_directory }, Core::Directory::CreateDirectories::Yes, 0700));
        TRY(write_json_file(master_password_path(m_directory), json));
    }

    m_salt = move(salt);
    m_verifier = move(verifier);
    forget(m_key);
    m_key = move(key);
    pin_in_memory(m_key);
    return {};
}

ErrorOr<void> MasterPassword::remove()
{
    if (!m_directory.is_empty() && FileSystem::exists(master_password_path(m_directory)))
        TRY(FileSystem::remove(master_password_path(m_directory), FileSystem::RecursionMode::Disallowed));
    m_salt.clear();
    m_verifier.clear();
    forget(m_key);
    return {};
}

ProfileKey::~ProfileKey()
{
    forget(m_key);
}

ErrorOr<ProfileKey> ProfileKey::ephemeral()
{
    ProfileKey key;
    key.m_key = TRY(random_bytes(key_size));
    pin_in_memory(key.m_key);
    return key;
}

ByteString ProfileKey::key_path() const
{
    return LexicalPath::join(m_directory, ByteString::formatted("{}.key", m_name)).string();
}

ErrorOr<void> ProfileKey::write_key_file(ReadonlyBytes contents) const
{
    TRY(Core::Directory::create(LexicalPath { m_directory }, Core::Directory::CreateDirectories::Yes, 0700));
    // NB: The key is written beside its file and moved over it, so the file holds the old key or the new one, never
    //     half of either.
    auto temporary_path = ByteString::formatted("{}.new", key_path());
    {
        auto file = TRY(Core::File::open(temporary_path, Core::File::OpenMode::Write | Core::File::OpenMode::Truncate, 0600));
        TRY(Core::System::fchmod(file->fd(), 0600));
        TRY(file->write_until_depleted(contents));
    }
    TRY(Core::System::rename(temporary_path, key_path()));
    return {};
}

void ProfileKey::remove_key_file() const
{
    if (!FileSystem::exists(key_path()))
        return;
    // NB: The file is overwritten before it goes, so the key does not linger on the disk.
    if (auto zeros = ByteBuffer::create_zeroed(sealed_key_size); !zeros.is_error()) {
        if (auto file = Core::File::open(key_path(), Core::File::OpenMode::Write); !file.is_error())
            (void)file.value()->write_until_depleted(zeros.value());
    }
    (void)FileSystem::remove(key_path(), FileSystem::RecursionMode::Disallowed);
}

ErrorOr<ProfileKey> ProfileKey::open(ByteString directory, StringView name, StringView keystore_label, UseSystemKeystore use_system_keystore, MasterPassword const& master_password)
{
    if (directory.is_empty())
        return ephemeral();

    ProfileKey profile_key;
    profile_key.m_directory = move(directory);
    profile_key.m_name = name;
    profile_key.m_keystore_label = keystore_label;
    profile_key.m_use_system_keystore = use_system_keystore;
    auto keystore_name = name.to_ascii_lowercase_string();

    Optional<ByteBuffer> file_contents;
    if (FileSystem::exists(profile_key.key_path())) {
        auto file = TRY(Core::File::open(profile_key.key_path(), Core::File::OpenMode::Read));
        file_contents = TRY(file->read_until_eof());
    }

    // 1. With a master password, the key is sealed in its file, and opens once the master password is entered.
    //    A copy a change of the master password left in the keystore goes, as it would open the key without it.
    if (master_password.is_set()) {
        if (use_system_keystore == UseSystemKeystore::Yes)
            (void)SystemKeystore::remove_secret(keystore_name, profile_key.m_directory);
        profile_key.m_protection = Protection::MasterPassword;
        if (master_password.is_unlocked())
            TRY(profile_key.unlock(master_password));
        return profile_key;
    }

    // 2. The key the system keystore keeps for the profile.
    if (use_system_keystore == UseSystemKeystore::Yes) {
        if (auto stored = SystemKeystore::load_secret(keystore_name, profile_key.m_directory); !stored.is_error() && stored.value().has_value() && stored.value()->size() == key_size) {
            profile_key.m_key = stored.release_value();
            pin_in_memory(profile_key.m_key);
            profile_key.m_protection = Protection::SystemKeystore;
        }
    }

    // 3. A key file, from a browser that kept the key there, or from a system without keystore.
    if (!profile_key.m_key.has_value() && file_contents.has_value() && file_contents->size() == key_size) {
        profile_key.m_key = file_contents.release_value();
        pin_in_memory(profile_key.m_key);
        profile_key.m_protection = Protection::File;
    }

    // 4. A new key.
    bool key_is_new = !profile_key.m_key.has_value();
    if (key_is_new) {
        profile_key.m_key = TRY(random_bytes(key_size));
        pin_in_memory(profile_key.m_key);
    }

    // The key moves into the system keystore where there is one, and its file goes. Without one, it stays in the file.
    if (profile_key.m_protection != Protection::SystemKeystore && use_system_keystore == UseSystemKeystore::Yes) {
        if (auto stored = SystemKeystore::store_secret(keystore_name, profile_key.m_directory, profile_key.m_keystore_label, *profile_key.m_key); !stored.is_error()) {
            profile_key.m_protection = Protection::SystemKeystore;
            profile_key.remove_key_file();
        } else {
            dbgln("Unable to keep the {} key in the system keystore: {}", keystore_name, stored.error());
        }
    }
    if (profile_key.m_protection != Protection::SystemKeystore) {
        profile_key.m_protection = Protection::File;
        if (key_is_new)
            TRY(profile_key.write_key_file(*profile_key.m_key));
    }
    return profile_key;
}

ErrorOr<void> ProfileKey::unlock(MasterPassword const& master_password)
{
    if (!master_password.is_unlocked())
        return Error::from_string_literal("The master password is locked");
    if (m_key.has_value())
        return {};

    if (FileSystem::exists(key_path())) {
        auto file = TRY(Core::File::open(key_path(), Core::File::OpenMode::Read));
        auto sealed = TRY(file->read_until_eof());
        m_key = TRY(Crypto::Cipher::aes_256_gcm_open(*master_password.key(), sealed));
        pin_in_memory(m_key);
        return {};
    }

    // NB: A store that came after the master password gets its key now, sealed from the start.
    auto key = TRY(random_bytes(key_size));
    auto sealed = TRY(Crypto::Cipher::aes_256_gcm_seal(*master_password.key(), key));
    TRY(write_key_file(sealed));
    m_key = move(key);
    pin_in_memory(m_key);
    return {};
}

void ProfileKey::lock()
{
    if (m_protection == Protection::MasterPassword)
        forget(m_key);
}

void ProfileKey::finish_master_password_change()
{
    if (exchange(m_keystore_copy_to_remove, false))
        (void)SystemKeystore::remove_secret(m_name.view().to_ascii_lowercase_string(), m_directory);
}

ErrorOr<void> ProfileKey::master_password_changed(MasterPassword const& master_password)
{
    if (m_directory.is_empty())
        return {};
    if (!m_key.has_value())
        return Error::from_string_literal("The key is locked");

    auto keystore_name = m_name.view().to_ascii_lowercase_string();
    if (master_password.is_set()) {
        if (!master_password.is_unlocked())
            return Error::from_string_literal("The master password is locked");
        auto sealed = TRY(Crypto::Cipher::aes_256_gcm_seal(*master_password.key(), *m_key));
        TRY(write_key_file(sealed));
        // NB: A key left in the keystore would open the secrets without the master password. It goes once the whole
        //     change is done, in finish_master_password_change(), so an interrupted change can still go back.
        m_keystore_copy_to_remove = m_protection == Protection::SystemKeystore;
        m_protection = Protection::MasterPassword;
        return {};
    }

    if (m_use_system_keystore == UseSystemKeystore::Yes) {
        if (auto stored = SystemKeystore::store_secret(keystore_name, m_directory, m_keystore_label, *m_key); !stored.is_error()) {
            remove_key_file();
            m_protection = Protection::SystemKeystore;
            return {};
        }
    }
    TRY(write_key_file(*m_key));
    m_protection = Protection::File;
    return {};
}

}
