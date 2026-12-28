/*
 * Copyright (c) 2026-present, the Dumango developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Span.h>
#include <LibTLS/OpenSSLForward.h>

struct stack_st_X509;

namespace RequestServer {

// The intermediate certificates the browser ships, as Firefox preloads the intermediates of the CCADB: the ones that
// lead to roots Mozilla trusts. A server that sends its chain without a cross-certificate, such as Let's Encrypt's
// Root YR signed by ISRG Root X1, still verifies, where fetching the issuer over AIA only finds the self-signed root
// no store trusts yet. They are only material to build a chain from and never trusted themselves.

// Uses `bundle`, DER certificates one after another, which has to outlive every verification.
void set_preloaded_intermediates(ReadonlyBytes bundle);

// Adds to `untrusted` the preloaded certificates that issued `leaf` or a certificate in `untrusted`, and those that
// issued them in turn. They follow the first `server_certificate_count` certificates, which the server sent.
void add_preloaded_issuers(stack_st_X509* untrusted, X509* leaf, int server_certificate_count);

}
