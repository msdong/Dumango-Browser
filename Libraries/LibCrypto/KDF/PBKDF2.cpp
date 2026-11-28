/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibCrypto/KDF/PBKDF2.h>
#include <LibCrypto/OpenSSL.h>
#include <openssl/evp.h>

namespace Crypto::KDF {

static ErrorOr<ByteBuffer> pbkdf2(EVP_MD const* digest, ReadonlyBytes password, ReadonlyBytes salt, u32 iterations, size_t length)
{
    auto key = TRY(ByteBuffer::create_zeroed(length));
    OPENSSL_TRY(PKCS5_PBKDF2_HMAC(reinterpret_cast<char const*>(password.data()), static_cast<int>(password.size()), salt.data(), static_cast<int>(salt.size()), static_cast<int>(iterations), digest, static_cast<int>(length), key.data()));
    return key;
}

ErrorOr<ByteBuffer> pbkdf2_hmac_sha1(ReadonlyBytes password, ReadonlyBytes salt, u32 iterations, size_t length)
{
    return pbkdf2(EVP_sha1(), password, salt, iterations, length);
}

ErrorOr<ByteBuffer> pbkdf2_hmac_sha256(ReadonlyBytes password, ReadonlyBytes salt, u32 iterations, size_t length)
{
    return pbkdf2(EVP_sha256(), password, salt, iterations, length);
}

}
