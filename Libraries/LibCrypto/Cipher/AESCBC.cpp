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

static ErrorOr<ByteBuffer> cbc_decrypt(EVP_CIPHER const* cipher, size_t block_size, ReadonlyBytes key, ReadonlyBytes iv, ReadonlyBytes ciphertext)
{
    if (ciphertext.is_empty() || ciphertext.size() % block_size != 0)
        return Error::from_string_literal("The ciphertext is not a whole number of blocks");

    auto plaintext = TRY(ByteBuffer::create_zeroed(ciphertext.size()));
    auto* ctx = OPENSSL_TRY_PTR(EVP_CIPHER_CTX_new());
    ScopeGuard const free_ctx = [&] { EVP_CIPHER_CTX_free(ctx); };
    OPENSSL_TRY(EVP_DecryptInit_ex(ctx, cipher, nullptr, key.data(), iv.data()));

    int length = 0;
    OPENSSL_TRY(EVP_DecryptUpdate(ctx, plaintext.data(), &length, ciphertext.data(), static_cast<int>(ciphertext.size())));
    int final_length = 0;
    if (EVP_DecryptFinal_ex(ctx, plaintext.data() + length, &final_length) != 1)
        return Error::from_string_literal("The key is wrong or the data was altered");
    plaintext.resize(length + final_length);
    return plaintext;
}

ErrorOr<ByteBuffer> aes_cbc_decrypt(ReadonlyBytes key, ReadonlyBytes iv, ReadonlyBytes ciphertext)
{
    if (iv.size() != 16)
        return Error::from_string_literal("AES-CBC needs a 16-byte IV");
    EVP_CIPHER const* cipher = key.size() == 16 ? EVP_aes_128_cbc() : key.size() == 24 ? EVP_aes_192_cbc() : key.size() == 32 ? EVP_aes_256_cbc() : nullptr;
    if (!cipher)
        return Error::from_string_literal("AES needs a 16, 24 or 32-byte key");
    return cbc_decrypt(cipher, 16, key, iv, ciphertext);
}

ErrorOr<ByteBuffer> aes_cbc_encrypt(ReadonlyBytes key, ReadonlyBytes iv, ReadonlyBytes plaintext)
{
    if (iv.size() != 16)
        return Error::from_string_literal("AES-CBC needs a 16-byte IV");
    EVP_CIPHER const* cipher = key.size() == 16 ? EVP_aes_128_cbc() : key.size() == 24 ? EVP_aes_192_cbc() : key.size() == 32 ? EVP_aes_256_cbc() : nullptr;
    if (!cipher)
        return Error::from_string_literal("AES needs a 16, 24 or 32-byte key");

    // NB: PKCS #7 padding adds a whole block at most.
    auto ciphertext = TRY(ByteBuffer::create_zeroed(plaintext.size() + 16));
    auto* ctx = OPENSSL_TRY_PTR(EVP_CIPHER_CTX_new());
    ScopeGuard const free_ctx = [&] { EVP_CIPHER_CTX_free(ctx); };
    OPENSSL_TRY(EVP_EncryptInit_ex(ctx, cipher, nullptr, key.data(), iv.data()));
    int length = 0;
    OPENSSL_TRY(EVP_EncryptUpdate(ctx, ciphertext.data(), &length, plaintext.data(), static_cast<int>(plaintext.size())));
    int final_length = 0;
    OPENSSL_TRY(EVP_EncryptFinal_ex(ctx, ciphertext.data() + length, &final_length));
    ciphertext.resize(length + final_length);
    return ciphertext;
}

ErrorOr<ByteBuffer> des_ede3_cbc_decrypt(ReadonlyBytes key, ReadonlyBytes iv, ReadonlyBytes ciphertext)
{
    if (key.size() != 24 || iv.size() != 8)
        return Error::from_string_literal("Triple DES needs a 24-byte key and an 8-byte IV");
    return cbc_decrypt(EVP_des_ede3_cbc(), 8, key, iv, ciphertext);
}

}
