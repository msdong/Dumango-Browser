/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Atomic.h>
#include <AK/AtomicRefCounted.h>
#include <AK/ByteBuffer.h>
#include <AK/Function.h>
#include <AK/Optional.h>
#include <AK/String.h>
#include <AK/Vector.h>
#include <AK/Mutex.h>
#include <LibWebView/Export.h>

// A security key, such as a YubiKey, that the user plugs in: on Linux the browser asks it over USB with libfido2, which
// speaks CTAP2 and, to older keys, U2F, and the key itself asks the user to touch it; on Windows the system's WebAuthn
// asks it, with its own dialog for the touch and the PIN.
namespace WebView::SecurityKey {

// Lets the browser stop a request that waits for the user to plug in or touch the key, as when the user cancels it.
class WEBVIEW_API Cancellation final : public AtomicRefCounted<Cancellation> {
public:
    static NonnullRefPtr<Cancellation> create() { return adopt_ref(*new Cancellation); }

    void cancel();
    bool is_cancelled() const { return m_cancelled.load(); }

    // The device a request currently waits on, which cancel() tells to stop waiting.
    void attach_device(void* device, int (*cancel_device)(void*));
    void detach_device();

private:
    Cancellation() = default;

    Atomic<bool> m_cancelled { false };
    Mutex m_lock;
    void* m_device { nullptr };
    int (*m_cancel_device)(void*) { nullptr };
};

struct AssertionRequest {
    String rp_id;
    // https://w3c.github.io/webauthn/#sctn-appid-extension: the AppID a key registered with U2F knows the site by.
    Optional<String> appid;
    // Windows's WebAuthn takes the client data itself, libfido2 its hash.
    ByteBuffer client_data_json;
    ByteBuffer client_data_hash;
    Vector<ByteBuffer> credential_ids;
    bool user_verification_required { false };
    // https://w3c.github.io/webauthn/#dom-userverificationrequirement-preferred: a key with a PIN is asked with it, as
    // Chrome does, so that the site sees the user verified.
    bool user_verification_preferred { false };
    Optional<String> pin;
    // With it, the request waits a while for a key to be plugged in, and the user can stop it.
    RefPtr<Cancellation> cancellation;
};

enum class Error : u8 {
    Unavailable,
    NoDevice,
    NoCredential,
    PinRequired,
    PinInvalid,
    AlreadyRegistered,
    TimedOut,
    Failed,
    Cancelled,
    // The site requires the user verified, which the key cannot do, as it has neither a PIN nor a built-in check.
    VerificationUnavailable,
};

struct Assertion {
    ByteBuffer credential_id;
    ByteBuffer authenticator_data;
    ByteBuffer signature;
    Optional<ByteBuffer> user_handle;
    bool appid_used { false };
};

using AssertionResult = Variant<Assertion, Error>;

struct CredentialRequest {
    String rp_id;
    String rp_name;
    ByteBuffer user_id;
    String user_name;
    String user_display_name;
    ByteBuffer client_data_json;
    ByteBuffer client_data_hash;
    // The credentials the site already has, which a key that holds one of them refuses to register again.
    Vector<ByteBuffer> excluded_credential_ids;
    bool user_verification_required { false };
    // https://w3c.github.io/webauthn/#dom-userverificationrequirement-preferred: a key with a PIN is asked with it, as
    // Chrome does, so that the site sees the user verified.
    bool user_verification_preferred { false };
    Optional<String> pin;
    RefPtr<Cancellation> cancellation;
};

// A new credential on the key: its ID, the authenticator data the key signed, and its P-256 public key.
struct Credential {
    ByteBuffer credential_id;
    ByteBuffer authenticator_data;
    ByteBuffer public_key_x;
    ByteBuffer public_key_y;
};

using CredentialResult = Variant<Credential, Error>;

// Whether the system can reach security keys at all.
WEBVIEW_API bool is_available();
// Whether the browser itself tells the user to plug in and touch the key. Windows shows a dialog of its own.
WEBVIEW_API bool needs_browser_prompt();

// Asks a plugged-in key on a worker thread, and answers on the event loop it was asked from.
WEBVIEW_API void get_assertion(AssertionRequest, Function<void(AssertionResult)>);
WEBVIEW_API void make_credential(CredentialRequest, Function<void(CredentialResult)>);

}
