/*
 * Copyright (c) 2026-present, the Dumango developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/StringView.h>

struct x509_store_ctx_st;

namespace RequestServer {

// Maps the CRLite filters of the profile, which must happen before the sandbox applies.
void load_revocation_filters(StringView directory);

// Checks the server's certificate against the filters once its chain is verified, and refuses one they say was revoked.
// Returns false and sets the verification error if so.
bool passes_revocation_filters(x509_store_ctx_st*);

}
