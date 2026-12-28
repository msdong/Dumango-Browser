/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibTLS/CertificateVerification.h>

#include <AK/Platform.h>

#if defined(AK_OS_WINDOWS)
#    include <LibTLS/SystemRootsWindows.h>
#endif

#include <openssl/ssl.h>
#include <openssl/x509_vfy.h>

namespace TLS {

int verify_certificate_chain(X509_STORE_CTX* context)
{
#if defined(AK_OS_WINDOWS)
    return verify_with_system_roots(context);
#else
    return X509_verify_cert(context);
#endif
}

void use_certificate_chain_verification(SSL_CTX* ssl_context)
{
    // NB: A negative result would suspend the handshake instead of failing it.
    SSL_CTX_set_cert_verify_callback(ssl_context, [](X509_STORE_CTX* context, void*) { return verify_certificate_chain(context) > 0 ? 1 : 0; }, nullptr);
}

}
