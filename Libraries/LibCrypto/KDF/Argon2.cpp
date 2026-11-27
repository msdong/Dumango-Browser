/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/ScopeGuard.h>
#include <LibCrypto/KDF/Argon2.h>
#include <LibCrypto/OpenSSL.h>
#include <openssl/core_names.h>
#include <openssl/kdf.h>
#include <openssl/params.h>

namespace Crypto::KDF {

ErrorOr<ByteBuffer> argon2id(ReadonlyBytes password, ReadonlyBytes salt, Argon2Parameters const& parameters, size_t output_size)
{
    // NB: OpenSSL rejects salts shorter than 8 bytes.
    if (salt.size() < 8)
        return Error::from_string_literal("Argon2 needs a salt of at least 8 bytes");

    auto* kdf = OPENSSL_TRY_PTR(EVP_KDF_fetch(nullptr, "ARGON2ID", nullptr));
    ScopeGuard const free_kdf = [&] { EVP_KDF_free(kdf); };
    auto* ctx = OPENSSL_TRY_PTR(EVP_KDF_CTX_new(kdf));
    ScopeGuard const free_ctx = [&] { EVP_KDF_CTX_free(ctx); };

    auto passes = parameters.passes;
    auto lanes = parameters.lanes;
    auto memory = parameters.memory_kib;
    OSSL_PARAM params[] = {
        OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_PASSWORD, const_cast<u8*>(password.data()), password.size()),
        OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_SALT, const_cast<u8*>(salt.data()), salt.size()),
        OSSL_PARAM_construct_uint32(OSSL_KDF_PARAM_ITER, &passes),
        OSSL_PARAM_construct_uint32(OSSL_KDF_PARAM_ARGON2_LANES, &lanes),
        OSSL_PARAM_construct_uint32(OSSL_KDF_PARAM_ARGON2_MEMCOST, &memory),
        OSSL_PARAM_construct_end(),
    };

    auto output = TRY(ByteBuffer::create_zeroed(output_size));
    OPENSSL_TRY(EVP_KDF_derive(ctx, output.data(), output.size(), params));
    return output;
}

}
