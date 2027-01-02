/*
 * Copyright (c) 2020, the SerenityOS developers.
 * Copyright (c) 2025, Altomani Gianluca <altomanigianluca@gmail.com>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibCompress/Zlib.h>

#include <zlib.h>

namespace Compress {

ErrorOr<NonnullOwnPtr<ZlibDecompressor>> ZlibDecompressor::create(MaybeOwned<Stream> stream)
{
    auto buffer = TRY(AK::FixedArray<u8>::create(16 * 1024));
    auto zstream = TRY(GenericZlibDecompressor::new_z_stream(MAX_WBITS));
    return adopt_nonnull_own_or_enomem(new (nothrow) ZlibDecompressor(move(buffer), move(stream), zstream));
}

ErrorOr<ByteBuffer> ZlibDecompressor::decompress_all(ReadonlyBytes bytes)
{
    return ::Compress::decompress_all<ZlibDecompressor>(bytes);
}

ErrorOr<ByteBuffer> ZlibDecompressor::decompress_at_most(ReadonlyBytes bytes, size_t maximum_size)
{
    return ::Compress::decompress_at_most<ZlibDecompressor>(bytes, maximum_size);
}

ErrorOr<ByteBuffer> ZlibCompressor::compress_all(ReadonlyBytes bytes)
{
    auto bound = compressBound(static_cast<uLong>(bytes.size()));
    auto output = TRY(ByteBuffer::create_uninitialized(bound));
    auto output_size = static_cast<uLongf>(bound);
    if (compress2(output.data(), &output_size, bytes.data(), static_cast<uLong>(bytes.size()), Z_DEFAULT_COMPRESSION) != Z_OK)
        return Error::from_string_literal("zlib could not compress the data");
    output.trim(output_size, false);
    return output;
}

}
