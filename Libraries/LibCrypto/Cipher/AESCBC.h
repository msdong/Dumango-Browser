/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/Error.h>

namespace Crypto::Cipher {

// AES in CBC mode with PKCS #7 padding, as other browsers store passwords with; it only decrypts what they wrote. The
// key's size picks AES-128, AES-192 or AES-256.
ErrorOr<ByteBuffer> aes_cbc_decrypt(ReadonlyBytes key, ReadonlyBytes iv, ReadonlyBytes ciphertext);
// Encrypts the same way, for files other password managers read, which authenticate the ciphertext themselves.
ErrorOr<ByteBuffer> aes_cbc_encrypt(ReadonlyBytes key, ReadonlyBytes iv, ReadonlyBytes plaintext);
inline ErrorOr<ByteBuffer> aes_128_cbc_decrypt(ReadonlyBytes key, ReadonlyBytes iv, ReadonlyBytes ciphertext) { return aes_cbc_decrypt(key, iv, ciphertext); }
// Triple DES in CBC mode, with which Firefox sealed saved passwords before it moved to AES.
ErrorOr<ByteBuffer> des_ede3_cbc_decrypt(ReadonlyBytes key, ReadonlyBytes iv, ReadonlyBytes ciphertext);

}
