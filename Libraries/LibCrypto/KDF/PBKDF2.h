/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/Error.h>

namespace Crypto::KDF {

// https://www.rfc-editor.org/rfc/rfc8018#section-5.2 with HMAC-SHA-1, as other browsers derive their storage keys.
ErrorOr<ByteBuffer> pbkdf2_hmac_sha1(ReadonlyBytes password, ReadonlyBytes salt, u32 iterations, size_t length);
ErrorOr<ByteBuffer> pbkdf2_hmac_sha256(ReadonlyBytes password, ReadonlyBytes salt, u32 iterations, size_t length);

}
