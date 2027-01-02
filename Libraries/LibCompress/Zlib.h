/*
 * Copyright (c) 2020, the SerenityOS developers.
 * Copyright (c) 2025, Altomani Gianluca <altomanigianluca@gmail.com>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/MaybeOwned.h>
#include <AK/Stream.h>
#include <LibCompress/GenericZlib.h>

namespace Compress {

class ZlibDecompressor final : public GenericZlibDecompressor {
public:
    static ErrorOr<NonnullOwnPtr<ZlibDecompressor>> create(MaybeOwned<Stream>);
    static ErrorOr<ByteBuffer> decompress_all(ReadonlyBytes);
    static ErrorOr<ByteBuffer> decompress_at_most(ReadonlyBytes, size_t maximum_size);

private:
    ZlibDecompressor(AK::FixedArray<u8> buffer, MaybeOwned<Stream> stream, z_stream* zstream)
        : GenericZlibDecompressor(move(buffer), move(stream), zstream)
    {
    }
};

class ZlibCompressor final {
public:
    // Compresses the data in one go into the zlib format (RFC 1950).
    static ErrorOr<ByteBuffer> compress_all(ReadonlyBytes);
};

}
