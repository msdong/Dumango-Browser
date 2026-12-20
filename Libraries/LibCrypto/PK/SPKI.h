/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Error.h>
#include <AK/Span.h>

namespace Crypto::PK {

enum class SPKIKeyType : u8 {
    RSA,
    ECP256,
};

// Verifies a signature over SHA-256 of message with a public key given as DER SubjectPublicKeyInfo: RSA with PKCS #1
// v1.5 padding and at least minimum_rsa_bits, or ECDSA on P-256 with a DER signature. Any other key fails.
ErrorOr<bool> spki_verify_sha256(SPKIKeyType, ReadonlyBytes subject_public_key_info, ReadonlyBytes message, ReadonlyBytes signature, int minimum_rsa_bits = 2048);

}
