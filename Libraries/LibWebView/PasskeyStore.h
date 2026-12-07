/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/ByteString.h>
#include <AK/Optional.h>
#include <AK/String.h>
#include <AK/Time.h>
#include <AK/Vector.h>
#include <AK/kmalloc.h>
#include <LibWebView/Forward.h>
#include <LibWebView/ProfileKey.h>

namespace WebView {

// A passkey: a key pair a site registered for one of its accounts. The private key never leaves the store unsealed.
struct Passkey {
    ByteBuffer credential_id;
    String rp_id;
    ByteBuffer user_handle;
    String user_name;
    String user_display_name;
    ByteBuffer sealed_private_key;
    UnixDateTime created_at;
    Optional<UnixDateTime> last_used_at;
};

// The browser's own authenticator, a platform authenticator in WebAuthn's terms. It keeps the passkeys of a profile in
// Passkeys.json, each private key sealed with AES-256-GCM with the profile's passkey key (see ProfileKey). A store
// without a directory lives only as long as the browser runs.
class WEBVIEW_API PasskeyStore {
public:
    AK_ALLOC_WITH_KMALLOC;

    using UseSystemKeystore = ProfileKey::UseSystemKeystore;
    static ErrorOr<PasskeyStore> create(ByteString directory, UseSystemKeystore = UseSystemKeystore::No, Optional<MasterPassword const&> = {});

    ProfileKey& profile_key() { return m_profile_key; }
    ProfileKey const& profile_key() const { return m_profile_key; }

    // COSE algorithm identifier of ECDSA with P-256 and SHA-256, the only one this authenticator supports.
    static constexpr i32 es256_algorithm = -7;

    struct Registration {
        ByteBuffer credential_id;
        ByteBuffer authenticator_data;
        ByteBuffer attestation_object;
        // The public key as DER SubjectPublicKeyInfo, which getPublicKey() returns.
        ByteBuffer public_key_spki;
    };
    // https://w3c.github.io/webauthn/#sctn-op-make-cred
    // A passkey of the same site and user handle is replaced, as the site created a new one for the same account.
    // The user is always present, as the user confirmed; verified only if the system checked who the user is.
    enum class UserVerified : bool {
        No,
        Yes,
    };
    ErrorOr<Registration> make_credential(String rp_id, ByteBuffer user_handle, String user_name, String user_display_name, ReadonlyBytes client_data_hash, UserVerified = UserVerified::No);

    struct Assertion {
        ByteBuffer credential_id;
        ByteBuffer authenticator_data;
        ByteBuffer signature;
        ByteBuffer user_handle;
    };
    // https://w3c.github.io/webauthn/#sctn-op-get-assertion
    // Whether the store notes when the passkey was used last. A private window leaves no such trace.
    enum class RecordUse : u8 {
        No,
        Yes,
    };
    ErrorOr<Assertion> get_assertion(ReadonlyBytes credential_id, StringView rp_id, ReadonlyBytes client_data_hash, UserVerified = UserVerified::No, RecordUse = RecordUse::Yes);

    Vector<Passkey> const& passkeys() const { return m_passkeys; }
    // The passkeys of the site, restricted to the allowed credentials if there are any, most recently used first.
    Vector<Passkey const*> passkeys_for(StringView rp_id, Vector<ByteBuffer> const& allowed_credential_ids = {}) const;
    bool remove(ReadonlyBytes credential_id);
    // The name the passkey is shown with here; the site keeps its own.
    bool rename(ReadonlyBytes credential_id, String display_name);

    // The public key of a P-256 credential as a SubjectPublicKeyInfo, and an attestation object of the format "none".

    static ByteBuffer subject_public_key_info(ReadonlyBytes x, ReadonlyBytes y);

    static ByteBuffer none_attestation_object(ReadonlyBytes authenticator_data);

private:
    PasskeyStore(ByteString directory, ProfileKey);


    static ByteBuffer authenticator_data(StringView rp_id, u8 flags, ReadonlyBytes attested_credential_data = {});

    void load();
    void persist() const;

    ByteString m_directory;
    ProfileKey m_profile_key;
    Vector<Passkey> m_passkeys;
};

}
