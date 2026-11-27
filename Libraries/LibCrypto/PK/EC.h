/*
 * Copyright (c) 2024-2025, Altomani Gianluca <altomanigianluca@gmail.com>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/Error.h>
#include <AK/Span.h>

namespace Crypto::PK {

ErrorOr<bool> ecdsa_verify(ReadonlyBytes x, ReadonlyBytes y, ReadonlyBytes digest, ReadonlyBytes r, ReadonlyBytes s);

// A key pair on the P-256 curve: the private key as PKCS #8 DER, and the coordinates of the public key.
struct ECKeyPair {
    ByteBuffer private_key_der;
    ByteBuffer x;
    ByteBuffer y;
};
ErrorOr<ECKeyPair> ecdsa_p256_generate_key_pair();

// Signs message with ECDSA over SHA-256 with the given PKCS #8 private key. The signature is DER-encoded, as WebAuthn
// and X.509 want it.
ErrorOr<ByteBuffer> ecdsa_p256_sign(ReadonlyBytes private_key_der, ReadonlyBytes message);

}
