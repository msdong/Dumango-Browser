/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

struct x509_store_ctx_st;

namespace TLS {

// X509_verify_cert() that also trusts the roots Windows trusts, but has not put into its store yet.
int verify_with_system_roots(x509_store_ctx_st* context);

}
