/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/ByteString.h>
#include <AK/HashMap.h>
#include <AK/Mutex.h>
#include <AK/ScopeGuard.h>
#include <AK/Time.h>
#include <LibTLS/SystemRootsWindows.h>

// Declares the timeout in CERT_CHAIN_PARA.
#define CERT_CHAIN_PARA_HAS_EXTRA_FIELDS

// NB: The OpenSSL headers undefine the names wincrypt.h takes from them, so they come last.
#include <AK/Windows.h>
#include <wincrypt.h>

#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/x509.h>
#include <openssl/x509_vfy.h>

namespace TLS {

// How long Windows may take to fetch a root, and how long a certificate it did not trust is not asked about again.
static constexpr DWORD retrieval_timeout_ms = 5000;
static constexpr auto rejection_lifetime = AK::Duration::from_seconds(10 * 60);
static constexpr size_t max_rejections = 256;

// Names a chain by its leaf and its length, as it is worth another question once a missing intermediate was fetched.
static ByteString chain_key(X509* leaf, STACK_OF(X509) * untrusted)
{
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int length = 0;
    if (X509_digest(leaf, EVP_sha256(), digest, &length) != 1)
        length = 0;
    return ByteString::formatted("{}:{}", StringView { digest, length }, sk_X509_num(untrusted));
}

// NB: DNS over HTTPS verifies its connections on another thread.
struct Rejections {
    Mutex mutex;
    HashMap<ByteString, MonotonicTime> times;

    static Rejections& the()
    {
        static Rejections rejections;
        return rejections;
    }

    bool contains(ByteString const& key)
    {
        MutexLocker locker(mutex);
        auto rejected_at = times.get(key);
        if (!rejected_at.has_value())
            return false;
        if (MonotonicTime::now_coarse() - *rejected_at < rejection_lifetime)
            return true;
        times.remove(key);
        return false;
    }

    void add(ByteString key)
    {
        MutexLocker locker(mutex);
        if (times.size() >= max_rejections)
            times.clear();
        times.set(move(key), MonotonicTime::now_coarse());
    }
};

// Whether the chain of `leaf` ends without a root the store trusts. Other errors are for the real verification to find.
static bool lacks_trusted_root(X509_STORE* store, X509* leaf, STACK_OF(X509) * untrusted)
{
    auto* probe = X509_STORE_CTX_new();
    if (!probe)
        return false;
    ScopeGuard free_probe = [&] { X509_STORE_CTX_free(probe); };
    if (X509_STORE_CTX_init(probe, store, leaf, untrusted) != 1)
        return false;
    // NB: The store may carry a callback that acts on what it sees, which only the real verification is meant for.
    X509_STORE_CTX_set_verify_cb(probe, [](int ok, X509_STORE_CTX*) { return ok; });
    if (X509_verify_cert(probe) == 1)
        return false;
    ERR_clear_error();

    switch (X509_STORE_CTX_get_error(probe)) {
    case X509_V_ERR_UNABLE_TO_GET_ISSUER_CERT:
    case X509_V_ERR_UNABLE_TO_GET_ISSUER_CERT_LOCALLY:
    case X509_V_ERR_UNABLE_TO_VERIFY_LEAF_SIGNATURE:
    case X509_V_ERR_SELF_SIGNED_CERT_IN_CHAIN:
        return true;
    default:
        return false;
    }
}

static bool add_to_store(HCERTSTORE store, X509* certificate)
{
    unsigned char* der = nullptr;
    auto length = i2d_X509(certificate, &der);
    if (length <= 0)
        return false;
    ScopeGuard free_der = [&] { OPENSSL_free(der); };
    return CertAddEncodedCertificateToStore(store, X509_ASN_ENCODING, der, static_cast<DWORD>(length), CERT_STORE_ADD_USE_EXISTING, nullptr);
}

static bool is_trusted_for_servers(PCCERT_CHAIN_CONTEXT chain)
{
    // NB: This also covers roots that Windows distrusts, or trusts only for certificates issued before some date.
    if (chain->TrustStatus.dwErrorStatus != CERT_TRUST_NO_ERROR || chain->cChain != 1)
        return false;

    SSL_EXTRA_CERT_CHAIN_POLICY_PARA server_policy {};
    server_policy.cbSize = sizeof(server_policy);
    server_policy.dwAuthType = AUTHTYPE_SERVER;
    CERT_CHAIN_POLICY_PARA policy {};
    policy.cbSize = sizeof(policy);
    policy.pvExtraPolicyPara = &server_policy;
    CERT_CHAIN_POLICY_STATUS status {};
    status.cbSize = sizeof(status);
    return CertVerifyCertificateChainPolicy(CERT_CHAIN_POLICY_SSL, chain, &policy, &status) && status.dwError == 0;
}

// The chain Windows trusts for `leaf`, from the certificate after it up to the root, or null. The caller owns it.
static STACK_OF(X509) * system_issuers_of(X509* leaf, STACK_OF(X509) * untrusted)
{
    auto store = CertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0, CERT_STORE_CREATE_NEW_FLAG, nullptr);
    if (!store)
        return nullptr;
    ScopeGuard close_store = [&] { CertCloseStore(store, 0); };
    for (int i = 0; i < sk_X509_num(untrusted); ++i)
        add_to_store(store, sk_X509_value(untrusted, i));

    unsigned char* der = nullptr;
    auto length = i2d_X509(leaf, &der);
    if (length <= 0)
        return nullptr;
    ScopeGuard free_der = [&] { OPENSSL_free(der); };
    auto const* certificate = CertCreateCertificateContext(X509_ASN_ENCODING, der, static_cast<DWORD>(length));
    if (!certificate)
        return nullptr;
    ScopeGuard free_certificate = [&] { CertFreeCertificateContext(certificate); };

    char server_authentication[] = szOID_PKIX_KP_SERVER_AUTH;
    LPSTR usages[] = { server_authentication };
    CERT_CHAIN_PARA parameters {};
    parameters.cbSize = sizeof(parameters);
    parameters.RequestedUsage.dwType = USAGE_MATCH_TYPE_AND;
    parameters.RequestedUsage.Usage.cUsageIdentifier = 1;
    parameters.RequestedUsage.Usage.rgpszUsageIdentifier = usages;
    parameters.dwUrlRetrievalTimeout = retrieval_timeout_ms;

    // NB: Missing intermediates are fetched by the network service itself, with its own proxy and privacy settings.
    PCCERT_CHAIN_CONTEXT chain = nullptr;
    if (!CertGetCertificateChain(nullptr, certificate, nullptr, store, &parameters, CERT_CHAIN_DISABLE_AIA, nullptr, &chain))
        return nullptr;
    ScopeGuard free_chain = [&] { CertFreeCertificateChain(chain); };
    if (!is_trusted_for_servers(chain))
        return nullptr;

    auto* issuers = sk_X509_new_null();
    if (!issuers)
        return nullptr;
    auto const& elements = *chain->rgpChain[0];
    for (DWORD i = 1; i < elements.cElement; ++i) {
        auto const* context = elements.rgpElement[i]->pCertContext;
        auto const* cursor = static_cast<unsigned char const*>(context->pbCertEncoded);
        auto* issuer = d2i_X509(nullptr, &cursor, static_cast<long>(context->cbCertEncoded));
        if (!issuer || sk_X509_push(issuers, issuer) <= 0) {
            X509_free(issuer);
            sk_X509_pop_free(issuers, X509_free);
            return nullptr;
        }
    }
    if (sk_X509_num(issuers) == 0) {
        sk_X509_free(issuers);
        return nullptr;
    }
    return issuers;
}

int verify_with_system_roots(X509_STORE_CTX* context)
{
    auto* leaf = X509_STORE_CTX_get0_cert(context);
    auto* untrusted = X509_STORE_CTX_get0_untrusted(context);
    if (!leaf || !lacks_trusted_root(X509_STORE_CTX_get0_store(context), leaf, untrusted))
        return X509_verify_cert(context);

    auto key = chain_key(leaf, untrusted);
    if (Rejections::the().contains(key))
        return X509_verify_cert(context);

    auto* issuers = system_issuers_of(leaf, untrusted);
    if (!issuers) {
        Rejections::the().add(move(key));
        return X509_verify_cert(context);
    }
    ScopeGuard free_issuers = [&] { sk_X509_pop_free(issuers, X509_free); };

    // Trust the root for this verification only, and build the chain from the intermediates Windows took.
    auto* trusted = sk_X509_new_null();
    ScopeGuard free_trusted = [&] { sk_X509_free(trusted); };
    if (!trusted || sk_X509_push(trusted, sk_X509_value(issuers, sk_X509_num(issuers) - 1)) <= 0)
        return X509_verify_cert(context);

    X509_STORE_CTX_set0_trusted_stack(context, trusted);
    X509_STORE_CTX_set0_untrusted(context, issuers);
    auto result = X509_verify_cert(context);
    X509_STORE_CTX_set0_untrusted(context, untrusted);
    return result;
}

}
