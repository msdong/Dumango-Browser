/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/Error.h>

namespace Crypto::PK {

// A key pair on the NIST P-256 curve: the private key as its 32 bytes, the public key as an uncompressed point of 65
// bytes, as Web Push hands them around.
struct P256KeyPair {
    ByteBuffer private_key;
    ByteBuffer public_key;
};

ErrorOr<P256KeyPair> p256_generate_key_pair();
// The shared secret of ECDH, the x coordinate of the shared point, 32 bytes.
ErrorOr<ByteBuffer> p256_ecdh(ReadonlyBytes private_key, ReadonlyBytes peer_public_key);

}

namespace Crypto::Cipher {

// AES-128-GCM with a 16-byte tag after the ciphertext, as RFC 8188 records carry it.
ErrorOr<ByteBuffer> aes_128_gcm_decrypt(ReadonlyBytes key, ReadonlyBytes nonce, ReadonlyBytes ciphertext_and_tag);
ErrorOr<ByteBuffer> aes_128_gcm_encrypt(ReadonlyBytes key, ReadonlyBytes nonce, ReadonlyBytes plaintext);

}
