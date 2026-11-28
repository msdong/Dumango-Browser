/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/ScopeGuard.h>
#include <LibCrypto/Cipher/AESCBC.h>
#include <LibCrypto/OpenSSL.h>
#include <openssl/evp.h>

namespace Crypto::Cipher {

ErrorOr<ByteBuffer> aes_128_cbc_decrypt(ReadonlyBytes key, ReadonlyBytes iv, ReadonlyBytes ciphertext)
{
    if (key.size() != 16 || iv.size() != 16)
        return Error::from_string_literal("AES-128-CBC needs a 16-byte key and IV");
    if (ciphertext.is_empty() || ciphertext.size() % 16 != 0)
        return Error::from_string_literal("The ciphertext is not a whole number of blocks");

    auto plaintext = TRY(ByteBuffer::create_zeroed(ciphertext.size()));
    auto* ctx = OPENSSL_TRY_PTR(EVP_CIPHER_CTX_new());
    ScopeGuard const free_ctx = [&] { EVP_CIPHER_CTX_free(ctx); };
    OPENSSL_TRY(EVP_DecryptInit_ex(ctx, EVP_aes_128_cbc(), nullptr, key.data(), iv.data()));

    int length = 0;
    OPENSSL_TRY(EVP_DecryptUpdate(ctx, plaintext.data(), &length, ciphertext.data(), static_cast<int>(ciphertext.size())));
    int final_length = 0;
    if (EVP_DecryptFinal_ex(ctx, plaintext.data() + length, &final_length) != 1)
        return Error::from_string_literal("The key is wrong or the data was altered");
    plaintext.resize(length + final_length);
    return plaintext;
}

}
