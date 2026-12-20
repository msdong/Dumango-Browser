/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibCrypto/OpenSSL.h>
#include <LibCrypto/PK/SPKI.h>
#include <openssl/evp.h>
#include <openssl/x509.h>

namespace Crypto::PK {

ErrorOr<bool> spki_verify_sha256(SPKIKeyType type, ReadonlyBytes subject_public_key_info, ReadonlyBytes message, ReadonlyBytes signature, int minimum_rsa_bits)
{
    if (subject_public_key_info.is_empty() || signature.is_empty())
        return false;
    auto const* cursor = subject_public_key_info.data();
    EVP_PKEY* key_pointer = d2i_PUBKEY(nullptr, &cursor, static_cast<long>(subject_public_key_info.size()));
    if (!key_pointer)
        return false;
    auto key = TRY(OpenSSL_PKEY::wrap(key_pointer));
    // NB: The DER must be the key and nothing after it.
    if (cursor != subject_public_key_info.data() + subject_public_key_info.size())
        return false;

    switch (type) {
    case SPKIKeyType::RSA:
        if (!EVP_PKEY_is_a(key.ptr(), "RSA") || EVP_PKEY_get_bits(key.ptr()) < minimum_rsa_bits)
            return false;
        break;
    case SPKIKeyType::ECP256: {
        if (!EVP_PKEY_is_a(key.ptr(), "EC"))
            return false;
        char group[64] = {};
        size_t length = 0;
        if (EVP_PKEY_get_group_name(key.ptr(), group, sizeof(group), &length) != 1 || StringView { group, length } != "prime256v1"sv)
            return false;
        break;
    }
    }

    auto ctx = TRY(OpenSSL_MD_CTX::create());
    if (EVP_DigestVerifyInit_ex(ctx.ptr(), nullptr, "SHA256", nullptr, nullptr, key.ptr(), nullptr) != 1)
        return false;
    return EVP_DigestVerify(ctx.ptr(), signature.data(), signature.size(), message.data(), message.size()) == 1;
}

}
