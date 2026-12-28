/*
 * Copyright (c) 2026-present, the Dumango developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/ByteBuffer.h>
#include <LibTest/TestCase.h>
#include <RequestServer/PreloadedIntermediates.h>

#include <openssl/ec.h>
#include <openssl/evp.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>

namespace {

struct Authority {
    EVP_PKEY* key { nullptr };
    X509* certificate { nullptr };
};

EVP_PKEY* new_key()
{
    // NB: EVP_EC_gen() casts the const away, which Windows builds refuse.
    char curve[] = "P-256";
    return EVP_PKEY_Q_keygen(nullptr, nullptr, "EC", curve);
}

void add_extension(X509* certificate, X509* issuer, int nid, char const* value)
{
    X509V3_CTX context;
    X509V3_set_ctx_nodb(&context);
    X509V3_set_ctx(&context, issuer, certificate, nullptr, nullptr, 0);
    auto* extension = X509V3_EXT_conf_nid(nullptr, &context, nid, value);
    VERIFY(extension);
    X509_add_ext(certificate, extension, -1);
    X509_EXTENSION_free(extension);
}

// A certificate for `subject_key` named `subject`, which `issuer` signs, or which signs itself without one.
X509* new_certificate(char const* subject, EVP_PKEY* subject_key, Authority const* issuer, bool is_authority)
{
    static long serial = 1;
    auto* certificate = X509_new();
    X509_set_version(certificate, 2);
    ASN1_INTEGER_set(X509_get_serialNumber(certificate), serial++);
    X509_gmtime_adj(X509_getm_notBefore(certificate), -3600);
    X509_gmtime_adj(X509_getm_notAfter(certificate), 3600 * 24);
    auto* name = X509_get_subject_name(certificate);
    X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_ASC, reinterpret_cast<unsigned char const*>(subject), -1, -1, 0);
    X509_set_issuer_name(certificate, issuer ? X509_get_subject_name(issuer->certificate) : name);
    X509_set_pubkey(certificate, subject_key);
    auto* signer = issuer ? issuer->certificate : certificate;
    add_extension(certificate, signer, NID_basic_constraints, is_authority ? "critical,CA:TRUE" : "critical,CA:FALSE");
    add_extension(certificate, signer, NID_key_usage, is_authority ? "critical,keyCertSign,cRLSign" : "critical,digitalSignature");
    add_extension(certificate, signer, NID_subject_key_identifier, "hash");
    if (issuer)
        add_extension(certificate, signer, NID_authority_key_identifier, "keyid:always");
    VERIFY(X509_sign(certificate, issuer ? issuer->key : subject_key, EVP_sha256()) > 0);
    return certificate;
}

Authority new_root(char const* subject)
{
    auto* key = new_key();
    return { key, new_certificate(subject, key, nullptr, true) };
}

ByteBuffer der_of(std::initializer_list<X509*> certificates)
{
    ByteBuffer bundle;
    for (auto* certificate : certificates) {
        unsigned char* der = nullptr;
        auto length = i2d_X509(certificate, &der);
        VERIFY(length > 0);
        bundle.append(der, length);
        OPENSSL_free(der);
    }
    return bundle;
}

// Verifies `leaf` against a store that trusts `root` only, with `sent` as what the server sent, `fetched` as what AIA
// fetched, and the preloaded issuers added.
bool verifies(X509* root, X509* leaf, std::initializer_list<X509*> sent, std::initializer_list<X509*> fetched = {})
{
    auto* store = X509_STORE_new();
    X509_STORE_add_cert(store, root);
    auto* untrusted = sk_X509_new_null();
    for (auto* certificate : sent)
        sk_X509_push(untrusted, certificate);
    for (auto* certificate : fetched)
        sk_X509_push(untrusted, certificate);
    RequestServer::add_preloaded_issuers(untrusted, leaf, static_cast<int>(sent.size()));
    auto* context = X509_STORE_CTX_new();
    X509_STORE_CTX_init(context, store, leaf, untrusted);
    auto verified = X509_verify_cert(context) == 1;
    X509_STORE_CTX_free(context);
    sk_X509_free(untrusted);
    X509_STORE_free(store);
    return verified;
}

}

// A new root that its old root cross-signs, as Let's Encrypt's ISRG Root X1 signs Root YR, with an intermediate the new
// root issued and a server that sends the intermediate only.
TEST_CASE(preloaded_cross_certificate_completes_chain_to_trusted_root)
{
    auto old_root = new_root("Old Root");
    auto new_root_authority = new_root("New Root");
    auto* cross_certificate = new_certificate("New Root", new_root_authority.key, &old_root, true);
    auto* intermediate_key = new_key();
    Authority intermediate { intermediate_key, new_certificate("Intermediate", intermediate_key, &new_root_authority, true) };
    auto* leaf_key = new_key();
    auto* leaf = new_certificate("example.test", leaf_key, &intermediate, false);
    auto unrelated = new_root("Unrelated Root");

    RequestServer::set_preloaded_intermediates({});
    EXPECT(!verifies(old_root.certificate, leaf, { intermediate.certificate }));
    // AIA finds the self-signed new root, which the store does not trust.
    EXPECT(!verifies(old_root.certificate, leaf, { intermediate.certificate }, { new_root_authority.certificate }));

    auto bundle = der_of({ unrelated.certificate, cross_certificate });
    RequestServer::set_preloaded_intermediates(bundle);
    EXPECT(verifies(old_root.certificate, leaf, { intermediate.certificate }));
    EXPECT(verifies(old_root.certificate, leaf, { intermediate.certificate }, { new_root_authority.certificate }));
    // The server itself may send the new root along.
    EXPECT(verifies(old_root.certificate, leaf, { intermediate.certificate, new_root_authority.certificate }));

    // The preloaded certificates are no trust anchors: a chain that ends at a root the store lacks still fails.
    EXPECT(!verifies(unrelated.certificate, leaf, { intermediate.certificate }));
    RequestServer::set_preloaded_intermediates({});

    for (auto* certificate : { old_root.certificate, new_root_authority.certificate, cross_certificate, intermediate.certificate, leaf, unrelated.certificate })
        X509_free(certificate);
    for (auto* key : { old_root.key, new_root_authority.key, intermediate_key, leaf_key, unrelated.key })
        EVP_PKEY_free(key);
}

// A preloaded certificate that only names the issuer, without having signed the certificate, is not added.
TEST_CASE(preloaded_certificate_with_same_name_but_other_key_is_ignored)
{
    auto trusted = new_root("Trusted Root");
    auto issuing = new_root("Issuing Root");
    auto* impostor_key = new_key();
    auto* impostor = new_certificate("Issuing Root", impostor_key, &trusted, true);
    auto* leaf_key = new_key();
    auto* leaf = new_certificate("example.test", leaf_key, &issuing, false);

    auto bundle = der_of({ impostor });
    RequestServer::set_preloaded_intermediates(bundle);
    EXPECT(!verifies(trusted.certificate, leaf, {}));
    RequestServer::set_preloaded_intermediates({});

    for (auto* certificate : { trusted.certificate, issuing.certificate, impostor, leaf })
        X509_free(certificate);
    for (auto* key : { trusted.key, issuing.key, impostor_key, leaf_key })
        EVP_PKEY_free(key);
}

// Two roots certify the same intermediate, as GTS Root R4 and GlobalSign's ECC root do for Google's WE1. The server sends
// the certificate that leads to a root the store trusts, and the bundle holds the other one.
TEST_CASE(preloaded_certificate_does_not_replace_the_one_the_server_sent)
{
    auto trusted = new_root("Trusted Root");
    auto missing = new_root("Missing Root");
    auto* intermediate_key = new_key();
    Authority sent { intermediate_key, new_certificate("Intermediate", intermediate_key, &trusted, true) };
    auto* preloaded = new_certificate("Intermediate", intermediate_key, &missing, true);
    auto* leaf_key = new_key();
    auto* leaf = new_certificate("example.test", leaf_key, &sent, false);

    auto bundle = der_of({ preloaded });
    RequestServer::set_preloaded_intermediates(bundle);
    EXPECT(verifies(trusted.certificate, leaf, { sent.certificate }));
    EXPECT(verifies(missing.certificate, leaf, {}));
    RequestServer::set_preloaded_intermediates({});

    for (auto* certificate : { trusted.certificate, missing.certificate, sent.certificate, preloaded, leaf })
        X509_free(certificate);
    for (auto* key : { trusted.key, missing.key, intermediate_key, leaf_key })
        EVP_PKEY_free(key);
}
