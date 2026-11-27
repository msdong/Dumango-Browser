/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibIPC/Decoder.h>
#include <LibIPC/Encoder.h>
#include <LibRequests/CertificateSummary.h>

namespace IPC {

template<>
ErrorOr<void> encode(Encoder& encoder, Requests::CertificateSummary const& summary)
{
    TRY(encoder.encode(summary.host));
    TRY(encoder.encode(summary.port));
    TRY(encoder.encode(summary.subject_common_name));
    TRY(encoder.encode(summary.subject_organization));
    TRY(encoder.encode(summary.issuer_common_name));
    TRY(encoder.encode(summary.issuer_organization));
    TRY(encoder.encode(summary.not_before));
    TRY(encoder.encode(summary.not_after));
    TRY(encoder.encode(summary.fingerprint));
    TRY(encoder.encode(summary.names));
    TRY(encoder.encode(summary.trusted_by_exception));
    return {};
}

template<>
ErrorOr<Requests::CertificateSummary> decode(Decoder& decoder)
{
    Requests::CertificateSummary summary;
    summary.host = TRY(decoder.decode<ByteString>());
    summary.port = TRY(decoder.decode<u16>());
    summary.subject_common_name = TRY(decoder.decode<ByteString>());
    summary.subject_organization = TRY(decoder.decode<ByteString>());
    summary.issuer_common_name = TRY(decoder.decode<ByteString>());
    summary.issuer_organization = TRY(decoder.decode<ByteString>());
    summary.not_before = TRY(decoder.decode<i64>());
    summary.not_after = TRY(decoder.decode<i64>());
    summary.fingerprint = TRY(decoder.decode<ByteString>());
    summary.names = TRY(decoder.decode<Vector<ByteString>>());
    summary.trusted_by_exception = TRY(decoder.decode<bool>());
    return summary;
}

}
