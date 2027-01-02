/*
 * Copyright (c) 2025, Altomani Gianluca <altomanigianluca@gmail.com>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/FixedArray.h>
#include <AK/MaybeOwned.h>
#include <AK/MemoryStream.h>
#include <AK/Stream.h>

extern "C" {
typedef struct z_stream_s z_stream;
}

namespace Compress {

class GenericZlibDecompressor : public Stream {
    AK_MAKE_NONCOPYABLE(GenericZlibDecompressor);

public:
    ~GenericZlibDecompressor() override;

    virtual ErrorOr<Bytes> read_some(Bytes) override;
    virtual ErrorOr<size_t> write_some(ReadonlyBytes) override;
    virtual bool is_eof() const override;
    virtual bool is_open() const override;
    virtual void close() override;

protected:
    GenericZlibDecompressor(AK::FixedArray<u8>, MaybeOwned<Stream>, z_stream*);

    static ErrorOr<z_stream*> new_z_stream(int window_bits);

private:
    MaybeOwned<Stream> m_stream;
    z_stream* m_zstream;

    bool m_eof { false };

    AK::FixedArray<u8> m_buffer;
};

template<class T>
ErrorOr<ByteBuffer> decompress_all(ReadonlyBytes bytes)
{
    auto input_stream = make<AK::FixedMemoryStream>(bytes);
    auto deflate_stream = TRY(T::create(MaybeOwned<Stream>(move(input_stream))));
    return TRY(deflate_stream->read_until_eof(4096));
}

// Gives up once there is more than the maximum: a few kilobytes of compressed data may hold many megabytes.
template<class T>
ErrorOr<ByteBuffer> decompress_at_most(ReadonlyBytes bytes, size_t maximum_size)
{
    auto stream = TRY(T::create(MaybeOwned<Stream>(make<AK::FixedMemoryStream>(bytes))));
    ByteBuffer output;
    while (!stream->is_eof()) {
        auto size_before = output.size();
        auto decompressed_size = TRY(stream->read_some(TRY(output.get_bytes_for_writing(4096)))).size();
        output.resize(size_before + decompressed_size);
        if (output.size() > maximum_size)
            return Error::from_string_literal("The data decompresses to too much");
    }
    return output;
}

}
