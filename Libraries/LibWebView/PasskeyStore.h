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
// Passkeys.json, each private key sealed with AES-256-GCM. The key that seals them is kept in the operating system's
// keystore (see SystemKeystore), or, where there is none, in a file beside them that only the user can read. A store
// without a directory lives only as long as the browser runs.
class WEBVIEW_API PasskeyStore {
public:
    AK_ALLOC_WITH_KMALLOC;

    enum class UseSystemKeystore : bool {
        No,
        Yes,
    };
    static ErrorOr<PasskeyStore> create(ByteString directory, UseSystemKeystore = UseSystemKeystore::No);

    // Whether the sealing key is in the operating system's keystore rather than in a file.
    bool key_is_in_system_keystore() const { return m_key_is_in_system_keystore; }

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
    ErrorOr<Registration> make_credential(String rp_id, ByteBuffer user_handle, String user_name, String user_display_name, ReadonlyBytes client_data_hash);

    struct Assertion {
        ByteBuffer credential_id;
        ByteBuffer authenticator_data;
        ByteBuffer signature;
        ByteBuffer user_handle;
    };
    // https://w3c.github.io/webauthn/#sctn-op-get-assertion
    ErrorOr<Assertion> get_assertion(ReadonlyBytes credential_id, StringView rp_id, ReadonlyBytes client_data_hash);

    Vector<Passkey> const& passkeys() const { return m_passkeys; }
    // The passkeys of the site, restricted to the allowed credentials if there are any, most recently used first.
    Vector<Passkey const*> passkeys_for(StringView rp_id, Vector<ByteBuffer> const& allowed_credential_ids = {}) const;
    bool remove(ReadonlyBytes credential_id);

private:
    PasskeyStore(ByteString directory, ByteBuffer key);

    static ByteBuffer authenticator_data(StringView rp_id, u8 flags, ReadonlyBytes attested_credential_data = {});

    void load();
    void persist() const;

    ByteString m_directory;
    ByteBuffer m_key;
    bool m_key_is_in_system_keystore { false };
    Vector<Passkey> m_passkeys;
};

}
