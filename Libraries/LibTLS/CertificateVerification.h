/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibTLS/OpenSSLForward.h>

struct x509_store_ctx_st;

namespace TLS {

// Verifies the certificate chain of `context` as X509_verify_cert() does, once per context.
//
// Windows keeps only the root certificates in its store that something on the computer needed before, and fetches the
// others when a program asks it to verify a chain. OpenSSL only reads the store, so that on a new computer it would
// reject websites whose root no other program needed yet. Where OpenSSL finds no trusted root, Windows is asked, and a
// root it trusts for servers is trusted for this one verification. OpenSSL still checks the whole chain.
int verify_certificate_chain(x509_store_ctx_st* context);

// Makes the connections of `ssl_context` verify certificates with verify_certificate_chain().
void use_certificate_chain_verification(SSL_CTX* ssl_context);

}
