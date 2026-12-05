/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/ScopeGuard.h>
#include <LibCrypto/OpenSSL.h>
#include <LibCrypto/PK/P256.h>
#include <openssl/bn.h>
#include <openssl/core_names.h>
#include <openssl/ec.h>
#include <openssl/evp.h>
#include <openssl/param_build.h>

namespace Crypto::PK {

static constexpr size_t private_key_size = 32;
static constexpr size_t public_key_size = 65;

ErrorOr<P256KeyPair> p256_generate_key_pair()
{
    auto* key = OPENSSL_TRY_PTR(EVP_PKEY_Q_keygen(nullptr, nullptr, "EC", "P-256"));
    ScopeGuard const free_key = [&] { EVP_PKEY_free(key); };

    P256KeyPair pair;
    pair.public_key = TRY(ByteBuffer::create_zeroed(public_key_size));
    size_t public_length = 0;
    OPENSSL_TRY(EVP_PKEY_get_octet_string_param(key, OSSL_PKEY_PARAM_PUB_KEY, pair.public_key.data(), pair.public_key.size(), &public_length));
    if (public_length != public_key_size)
        return Error::from_string_literal("Unexpected size of a P-256 public key");

    BIGNUM* private_number = nullptr;
    OPENSSL_TRY(EVP_PKEY_get_bn_param(key, OSSL_PKEY_PARAM_PRIV_KEY, &private_number));
    ScopeGuard const free_number = [&] { BN_clear_free(private_number); };
    pair.private_key = TRY(ByteBuffer::create_zeroed(private_key_size));
    if (BN_bn2binpad(private_number, pair.private_key.data(), private_key_size) != static_cast<int>(private_key_size))
        return Error::from_string_literal("Unexpected size of a P-256 private key");
    return pair;
}

static ErrorOr<EVP_PKEY*> key_from(ReadonlyBytes private_key, ReadonlyBytes public_key)
{
    auto* builder = OPENSSL_TRY_PTR(OSSL_PARAM_BLD_new());
    ScopeGuard const free_builder = [&] { OSSL_PARAM_BLD_free(builder); };
    BIGNUM* private_number = nullptr;
    ScopeGuard const free_number = [&] { BN_clear_free(private_number); };
    OPENSSL_TRY(OSSL_PARAM_BLD_push_utf8_string(builder, OSSL_PKEY_PARAM_GROUP_NAME, "prime256v1", 0));
    if (!public_key.is_empty())
        OPENSSL_TRY(OSSL_PARAM_BLD_push_octet_string(builder, OSSL_PKEY_PARAM_PUB_KEY, public_key.data(), public_key.size()));
    if (!private_key.is_empty()) {
        private_number = OPENSSL_TRY_PTR(BN_bin2bn(private_key.data(), static_cast<int>(private_key.size()), nullptr));
        OPENSSL_TRY(OSSL_PARAM_BLD_push_BN(builder, OSSL_PKEY_PARAM_PRIV_KEY, private_number));
    }
    auto* parameters = OPENSSL_TRY_PTR(OSSL_PARAM_BLD_to_param(builder));
    ScopeGuard const free_parameters = [&] { OSSL_PARAM_free(parameters); };

    auto* context = OPENSSL_TRY_PTR(EVP_PKEY_CTX_new_from_name(nullptr, "EC", nullptr));
    ScopeGuard const free_context = [&] { EVP_PKEY_CTX_free(context); };
    OPENSSL_TRY(EVP_PKEY_fromdata_init(context));
    EVP_PKEY* key = nullptr;
    OPENSSL_TRY(EVP_PKEY_fromdata(context, &key, private_key.is_empty() ? EVP_PKEY_PUBLIC_KEY : EVP_PKEY_KEYPAIR, parameters));
    return key;
}

ErrorOr<ByteBuffer> p256_ecdh(ReadonlyBytes private_key, ReadonlyBytes peer_public_key)
{
    if (private_key.size() != private_key_size || peer_public_key.size() != public_key_size || peer_public_key[0] != 0x04)
        return Error::from_string_literal("A P-256 key is not of the expected size");

    auto* own = TRY(key_from(private_key, {}));
    ScopeGuard const free_own = [&] { EVP_PKEY_free(own); };
    // NB: Reading the peer's point checks that it lies on the curve.
    auto* peer = TRY(key_from({}, peer_public_key));
    ScopeGuard const free_peer = [&] { EVP_PKEY_free(peer); };

    auto* context = OPENSSL_TRY_PTR(EVP_PKEY_CTX_new(own, nullptr));
    ScopeGuard const free_context = [&] { EVP_PKEY_CTX_free(context); };
    OPENSSL_TRY(EVP_PKEY_derive_init(context));
    OPENSSL_TRY(EVP_PKEY_derive_set_peer(context, peer));
    size_t length = 0;
    OPENSSL_TRY(EVP_PKEY_derive(context, nullptr, &length));
    auto secret = TRY(ByteBuffer::create_zeroed(length));
    OPENSSL_TRY(EVP_PKEY_derive(context, secret.data(), &length));
    secret.resize(length);
    return secret;
}

}

namespace Crypto::Cipher {

static constexpr size_t tag_size = 16;

ErrorOr<ByteBuffer> aes_128_gcm_decrypt(ReadonlyBytes key, ReadonlyBytes nonce, ReadonlyBytes ciphertext_and_tag)
{
    if (key.size() != 16 || nonce.size() != 12 || ciphertext_and_tag.size() < tag_size)
        return Error::from_string_literal("AES-128-GCM needs a 16-byte key, a 12-byte nonce and a tag");
    auto ciphertext = ciphertext_and_tag.slice(0, ciphertext_and_tag.size() - tag_size);
    auto tag = ciphertext_and_tag.slice(ciphertext_and_tag.size() - tag_size);

    auto plaintext = TRY(ByteBuffer::create_zeroed(ciphertext.size()));
    auto* ctx = OPENSSL_TRY_PTR(EVP_CIPHER_CTX_new());
    ScopeGuard const free_ctx = [&] { EVP_CIPHER_CTX_free(ctx); };
    OPENSSL_TRY(EVP_DecryptInit_ex(ctx, EVP_aes_128_gcm(), nullptr, key.data(), nonce.data()));
    int length = 0;
    if (!ciphertext.is_empty())
        OPENSSL_TRY(EVP_DecryptUpdate(ctx, plaintext.data(), &length, ciphertext.data(), static_cast<int>(ciphertext.size())));
    OPENSSL_TRY(EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_TAG, tag_size, const_cast<u8*>(tag.data())));
    int final_length = 0;
    if (EVP_DecryptFinal_ex(ctx, plaintext.data() + length, &final_length) != 1)
        return Error::from_string_literal("The key is wrong or the data was altered");
    plaintext.resize(length + final_length);
    return plaintext;
}

ErrorOr<ByteBuffer> aes_128_gcm_encrypt(ReadonlyBytes key, ReadonlyBytes nonce, ReadonlyBytes plaintext)
{
    if (key.size() != 16 || nonce.size() != 12)
        return Error::from_string_literal("AES-128-GCM needs a 16-byte key and a 12-byte nonce");
    auto output = TRY(ByteBuffer::create_zeroed(plaintext.size() + tag_size));
    auto* ctx = OPENSSL_TRY_PTR(EVP_CIPHER_CTX_new());
    ScopeGuard const free_ctx = [&] { EVP_CIPHER_CTX_free(ctx); };
    OPENSSL_TRY(EVP_EncryptInit_ex(ctx, EVP_aes_128_gcm(), nullptr, key.data(), nonce.data()));
    int length = 0;
    if (!plaintext.is_empty())
        OPENSSL_TRY(EVP_EncryptUpdate(ctx, output.data(), &length, plaintext.data(), static_cast<int>(plaintext.size())));
    int final_length = 0;
    OPENSSL_TRY(EVP_EncryptFinal_ex(ctx, output.data() + length, &final_length));
    OPENSSL_TRY(EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, tag_size, output.data() + length + final_length));
    output.resize(length + final_length + tag_size);
    return output;
}

}
