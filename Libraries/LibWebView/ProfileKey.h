/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/ByteString.h>
#include <AK/Error.h>
#include <AK/Optional.h>
#include <AK/StringView.h>
#include <AK/kmalloc.h>
#include <LibWebView/Forward.h>

namespace WebView {

// The master password a user may set for a profile. It never stays on the disk: MasterPassword.json holds a salt, the
// Argon2id parameters and a value sealed with the derived key, by which a password is checked. The derived key seals
// the keys of the profile's passkeys and passwords in place of the operating system's keystore.
class WEBVIEW_API MasterPassword {
public:
    AK_ALLOC_WITH_KMALLOC;

    static MasterPassword load(ByteString directory);
    ~MasterPassword();

    bool is_set() const { return !m_salt.is_empty(); }
    bool is_unlocked() const { return m_key.has_value(); }
    Optional<ByteBuffer> const& key() const { return m_key; }

    // Whether the password is the right one. If it is, the master password stays unlocked until lock().
    ErrorOr<bool> unlock(StringView password);
    // The same with the key the password derives, kept where the system guards it; it is checked like a password.
    ErrorOr<bool> unlock_with_key(ReadonlyBytes key);
    void lock();

    // Sets a new master password, which is then unlocked, or removes it.
    ErrorOr<void> set(StringView password);
    ErrorOr<void> remove();

    static constexpr size_t minimum_length = 8;

private:
    explicit MasterPassword(ByteString directory);
    ErrorOr<ByteBuffer> derive(StringView password, ReadonlyBytes salt) const;

    ByteString m_directory;
    ByteBuffer m_salt;
    ByteBuffer m_verifier;
    Optional<ByteBuffer> m_key;
};

// The key that seals one kind of secret of a profile. It is kept in the operating system's keystore, or in a file in
// the profile that only the user can read, sealed with the master password if there is one. A key that the master
// password seals is locked until the user enters it.
class WEBVIEW_API ProfileKey {
public:
    AK_ALLOC_WITH_KMALLOC;

    enum class UseSystemKeystore : bool {
        No,
        Yes,
    };

    enum class Protection : u8 {
        Memory,
        SystemKeystore,
        File,
        MasterPassword,
    };

    // A key of a store without directory, which lives only as long as the browser runs.
    static ErrorOr<ProfileKey> ephemeral();
    // name is the base of the key file and the secret's name in the system keystore.
    static ErrorOr<ProfileKey> open(ByteString directory, StringView name, StringView keystore_label, UseSystemKeystore, MasterPassword const&);

    ~ProfileKey();
    ProfileKey(ProfileKey&&) = default;
    ProfileKey& operator=(ProfileKey&&) = default;

    bool is_locked() const { return !m_key.has_value(); }
    ReadonlyBytes key() const { return m_key->bytes(); }
    Protection protection() const { return m_protection; }

    // Opens a key that the master password seals, or creates it if the profile has none yet.
    ErrorOr<void> unlock(MasterPassword const&);
    void lock();

    // Moves the key to where it belongs once the master password was set (sealed with it) or removed (to the keystore,
    // or a file without one).
    ErrorOr<void> master_password_changed(MasterPassword const&);
    // Removes what the change left for the end, once all of it is done.
    void finish_master_password_change();

private:
    ProfileKey() = default;

    ByteString key_path() const;
    ErrorOr<void> write_key_file(ReadonlyBytes) const;
    void remove_key_file() const;

    ByteString m_directory;
    ByteString m_name;
    ByteString m_keystore_label;
    UseSystemKeystore m_use_system_keystore { UseSystemKeystore::No };
    Optional<ByteBuffer> m_key;
    Protection m_protection { Protection::Memory };
    bool m_keystore_copy_to_remove { false };
};

}
