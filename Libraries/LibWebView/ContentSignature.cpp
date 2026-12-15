/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Base64.h>
#include <AK/ScopeGuard.h>
#include <LibCRLite/FilterSet.h>
#include <LibWebView/ContentSignature.h>
#include <openssl/ecdsa.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/x509v3.h>

namespace WebView::ContentSignature {

// SHA-256 of Mozilla's root-ca-production-amo, which Firefox pins for content signatures.
static constexpr Array<u8, 32> pinned_root {
    0xC8, 0xA8, 0x0E, 0x9A, 0xFA, 0xEF, 0x4E, 0x21, 0x9B, 0x6F, 0xB5, 0xD7, 0xA7, 0x1D, 0x0F, 0x10,
    0x12, 0x23, 0xBA, 0xC5, 0x00, 0x1A, 0xC2, 0x8F, 0x9B, 0x0D, 0x43, 0xDC, 0x59, 0xA1, 0x06, 0xDB
};

static bool is_pinned_root(X509* certificate)
{
    unsigned char* der = nullptr;
    auto length = i2d_X509(certificate, &der);
    ScopeGuard free_der = [&] { OPENSSL_free(der); };
    return length > 0 && CRLite::sha256({ der, static_cast<size_t>(length) }) == pinned_root;
}

static ErrorOr<void> verify_chain(STACK_OF(X509)* certificates, StringView host, UnixDateTime at)
{
    auto count = sk_X509_num(certificates);
    if (count < 2)
        return Error::from_string_literal("The signer's certificate chain is too short");
    auto* leaf = sk_X509_value(certificates, 0);
    auto* root = sk_X509_value(certificates, count - 1);
    if (!is_pinned_root(root))
        return Error::from_string_literal("The signer's certificate chain does not end at Mozilla's root");

    auto* store = X509_STORE_new();
    auto* untrusted = sk_X509_new_null();
    auto* context = X509_STORE_CTX_new();
    ScopeGuard free_all = [&] {
        X509_STORE_CTX_free(context);
        sk_X509_free(untrusted);
        X509_STORE_free(store);
    };
    if (!store || !untrusted || !context || X509_STORE_add_cert(store, root) != 1)
        return Error::from_string_literal("Out of memory");
    for (int i = 1; i < count - 1; ++i)
        sk_X509_push(untrusted, sk_X509_value(certificates, i));
    if (X509_STORE_CTX_init(context, store, leaf, untrusted) != 1)
        return Error::from_string_literal("Out of memory");
    X509_STORE_CTX_set_time(context, 0, static_cast<time_t>(at.seconds_since_epoch()));
    if (X509_verify_cert(context) != 1)
        return Error::from_string_literal("The signer's certificate chain is not valid");

    auto host_string = host.to_byte_string();
    if (X509_check_host(leaf, host_string.characters(), host_string.length(), X509_CHECK_FLAG_NEVER_CHECK_SUBJECT, nullptr) != 1)
        return Error::from_string_literal("The signer's certificate is for another host");
    if (!(X509_get_extension_flags(leaf) & EXFLAG_XKUSAGE) || !(X509_get_extended_key_usage(leaf) & XKU_CODE_SIGN))
        return Error::from_string_literal("The signer's certificate is not for signing");
    return {};
}

static ErrorOr<ByteBuffer> der_signature(StringView signature)
{
    auto raw = TRY(decode_base64url(signature));
    if (raw.size() != 96)
        return Error::from_string_literal("The signature is not a P-384 signature");
    auto* ecdsa = ECDSA_SIG_new();
    auto* r = BN_bin2bn(raw.data(), 48, nullptr);
    auto* s = BN_bin2bn(raw.data() + 48, 48, nullptr);
    if (!ecdsa || !r || !s || ECDSA_SIG_set0(ecdsa, r, s) != 1) {
        BN_free(r);
        BN_free(s);
        ECDSA_SIG_free(ecdsa);
        return Error::from_string_literal("Out of memory");
    }
    unsigned char* der = nullptr;
    auto length = i2d_ECDSA_SIG(ecdsa, &der);
    ECDSA_SIG_free(ecdsa);
    ScopeGuard free_der = [&] { OPENSSL_free(der); };
    if (length <= 0)
        return Error::from_string_literal("Out of memory");
    return ByteBuffer::copy(der, length);
}

ErrorOr<void> verify(ReadonlyBytes payload, StringView signature, ReadonlyBytes chain_pem, StringView host, UnixDateTime at)
{
    auto* certificates = sk_X509_new_null();
    ScopeGuard free_certificates = [&] { sk_X509_pop_free(certificates, X509_free); };
    auto* bio = BIO_new_mem_buf(chain_pem.data(), static_cast<int>(chain_pem.size()));
    if (!certificates || !bio) {
        BIO_free(bio);
        return Error::from_string_literal("Out of memory");
    }
    while (auto* certificate = PEM_read_bio_X509(bio, nullptr, nullptr, nullptr))
        sk_X509_push(certificates, certificate);
    BIO_free(bio);
    ERR_clear_error();
    TRY(verify_chain(certificates, host, at));

    auto* key = X509_get0_pubkey(sk_X509_value(certificates, 0));
    if (!key || !EVP_PKEY_is_a(key, "EC") || EVP_PKEY_get_bits(key) != 384)
        return Error::from_string_literal("The signer's key is not a P-384 key");
    auto der = TRY(der_signature(signature));
    auto* context = EVP_MD_CTX_new();
    auto verified = context && EVP_DigestVerifyInit(context, nullptr, EVP_sha384(), nullptr, key) == 1
        && EVP_DigestVerify(context, der.data(), der.size(), payload.data(), payload.size()) == 1;
    EVP_MD_CTX_free(context);
    if (!verified) {
        ERR_clear_error();
        return Error::from_string_literal("The signature does not match");
    }
    return {};
}

}
