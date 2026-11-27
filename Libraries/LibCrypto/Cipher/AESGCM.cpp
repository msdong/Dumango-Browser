/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/ScopeGuard.h>
#include <LibCrypto/Cipher/AESGCM.h>
#include <LibCrypto/OpenSSL.h>
#include <openssl/evp.h>
#include <openssl/rand.h>

namespace Crypto::Cipher {

static constexpr size_t nonce_size = 12;
static constexpr size_t tag_size = 16;
static constexpr size_t key_size = 32;

ErrorOr<ByteBuffer> aes_256_gcm_seal(ReadonlyBytes key, ReadonlyBytes plaintext)
{
    if (key.size() != key_size)
        return Error::from_string_literal("AES-256-GCM needs a 32-byte key");

    auto sealed = TRY(ByteBuffer::create_zeroed(nonce_size + plaintext.size() + tag_size));
    OPENSSL_TRY(RAND_bytes(sealed.data(), nonce_size));

    auto* ctx = OPENSSL_TRY_PTR(EVP_CIPHER_CTX_new());
    ScopeGuard const free_ctx = [&] { EVP_CIPHER_CTX_free(ctx); };
    OPENSSL_TRY(EVP_EncryptInit_ex(ctx, EVP_aes_256_gcm(), nullptr, key.data(), sealed.data()));

    int length = 0;
    OPENSSL_TRY(EVP_EncryptUpdate(ctx, sealed.data() + nonce_size, &length, plaintext.data(), static_cast<int>(plaintext.size())));
    int final_length = 0;
    OPENSSL_TRY(EVP_EncryptFinal_ex(ctx, sealed.data() + nonce_size + length, &final_length));
    OPENSSL_TRY(EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, tag_size, sealed.data() + nonce_size + plaintext.size()));
    return sealed;
}

ErrorOr<ByteBuffer> aes_256_gcm_open(ReadonlyBytes key, ReadonlyBytes sealed)
{
    if (key.size() != key_size)
        return Error::from_string_literal("AES-256-GCM needs a 32-byte key");
    if (sealed.size() < nonce_size + tag_size)
        return Error::from_string_literal("The sealed data is too short");

    auto ciphertext = sealed.slice(nonce_size, sealed.size() - nonce_size - tag_size);
    auto plaintext = TRY(ByteBuffer::create_zeroed(ciphertext.size()));

    auto* ctx = OPENSSL_TRY_PTR(EVP_CIPHER_CTX_new());
    ScopeGuard const free_ctx = [&] { EVP_CIPHER_CTX_free(ctx); };
    OPENSSL_TRY(EVP_DecryptInit_ex(ctx, EVP_aes_256_gcm(), nullptr, key.data(), sealed.data()));

    int length = 0;
    OPENSSL_TRY(EVP_DecryptUpdate(ctx, plaintext.data(), &length, ciphertext.data(), static_cast<int>(ciphertext.size())));
    OPENSSL_TRY(EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_TAG, tag_size, const_cast<u8*>(sealed.data() + sealed.size() - tag_size)));
    int final_length = 0;
    if (EVP_DecryptFinal_ex(ctx, plaintext.data() + length, &final_length) != 1)
        return Error::from_string_literal("The sealed data was altered or the key is wrong");
    return plaintext;
}

}
