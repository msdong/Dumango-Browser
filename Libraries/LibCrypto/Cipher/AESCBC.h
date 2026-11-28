/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/Error.h>

namespace Crypto::Cipher {

// AES-128 in CBC mode with PKCS #7 padding, as other browsers store passwords with; it only decrypts what they wrote.
ErrorOr<ByteBuffer> aes_128_cbc_decrypt(ReadonlyBytes key, ReadonlyBytes iv, ReadonlyBytes ciphertext);

}
