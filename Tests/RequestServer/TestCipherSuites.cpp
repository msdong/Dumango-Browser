/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/ScopeGuard.h>
#include <LibTest/TestCase.h>
#include <RequestServer/CURL.h>
#include <openssl/ssl.h>

TEST_CASE(connections_offer_no_finite_field_diffie_hellman)
{
    if (!RequestServer::curl_uses_openssl())
        return;

    auto* context = SSL_CTX_new(TLS_client_method());
    VERIFY(context);
    ScopeGuard free_context = [&] { SSL_CTX_free(context); };
    EXPECT_EQ(RequestServer::configure_ssl_context(nullptr, context, nullptr), CURLE_OK);

    auto* ssl = SSL_new(context);
    VERIFY(ssl);
    ScopeGuard free_ssl = [&] { SSL_free(ssl); };
    // NB: Only the suites that go into the ClientHello.
    auto* ciphers = SSL_get1_supported_ciphers(ssl);
    VERIFY(ciphers);
    ScopeGuard free_ciphers = [&] { sk_SSL_CIPHER_free(ciphers); };

    size_t ecdhe_suites = 0;
    size_t tls_1_3_suites = 0;
    for (int i = 0; i < sk_SSL_CIPHER_num(ciphers); ++i) {
        auto key_exchange = SSL_CIPHER_get_kx_nid(sk_SSL_CIPHER_value(ciphers, i));
        EXPECT_NE(key_exchange, NID_kx_dhe);
        EXPECT_NE(key_exchange, NID_kx_dhe_psk);
        if (key_exchange == NID_kx_ecdhe)
            ++ecdhe_suites;
        if (key_exchange == NID_kx_any)
            ++tls_1_3_suites;
    }
    EXPECT(ecdhe_suites > 0);
    EXPECT(tls_1_3_suites > 0);
}
