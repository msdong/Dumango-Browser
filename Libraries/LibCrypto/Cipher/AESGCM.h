/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/Error.h>

namespace Crypto::Cipher {

// Authenticated encryption with AES-256 in GCM mode. A sealed box is the 12-byte nonce, the ciphertext and the 16-byte
// tag, in that order, so it can be stored as it is.
ErrorOr<ByteBuffer> aes_256_gcm_seal(ReadonlyBytes key, ReadonlyBytes plaintext);
ErrorOr<ByteBuffer> aes_256_gcm_open(ReadonlyBytes key, ReadonlyBytes sealed);

}
