/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/Error.h>
#include <AK/Optional.h>
#include <LibGfx/Forward.h>

namespace Gfx {

struct WebPEncoderOptions {
    Optional<ReadonlyBytes> icc_data;
    // 0 to 100. 100 asks for a lossless image, like in other browsers.
    u8 quality { 80 };
};

class WebPWriter {
public:
    using Options = WebPEncoderOptions;

    static ErrorOr<ByteBuffer> encode(Bitmap const&, Options const& = {});

private:
    WebPWriter() = delete;
};

}
