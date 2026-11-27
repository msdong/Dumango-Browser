/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/Error.h>

namespace Crypto::KDF {

// https://www.rfc-editor.org/rfc/rfc9106
struct Argon2Parameters {
    u32 passes { 3 };
    u32 lanes { 4 };
    u32 memory_kib { 64 * 1024 };
};

// Argon2id, the variant RFC 9106 recommends for passwords, with version 0x13.
ErrorOr<ByteBuffer> argon2id(ReadonlyBytes password, ReadonlyBytes salt, Argon2Parameters const&, size_t output_size);

}
