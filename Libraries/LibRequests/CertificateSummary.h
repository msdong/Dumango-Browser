/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteString.h>
#include <AK/Types.h>
#include <AK/Vector.h>
#include <LibIPC/Forward.h>

namespace Requests {

// What the browser shows of the certificate a site presented over a secure connection: who it was issued to and by,
// how long it is valid, and its fingerprint.
struct CertificateSummary {
    ByteString host;
    u16 port { 0 };
    ByteString subject_common_name;
    ByteString subject_organization;
    ByteString issuer_common_name;
    ByteString issuer_organization;
    // Seconds since the Unix epoch.
    i64 not_before { 0 };
    i64 not_after { 0 };
    // The hex-encoded SHA-256 digest of the certificate's DER encoding.
    ByteString fingerprint;
    // The DNS names and addresses the certificate is valid for.
    Vector<ByteString> names;
    // The connection is secure only because the user trusted this certificate, which nothing else vouches for.
    bool trusted_by_exception { false };

    bool operator==(CertificateSummary const&) const = default;
};

}

namespace IPC {

template<>
ErrorOr<void> encode(Encoder&, Requests::CertificateSummary const&);
template<>
ErrorOr<Requests::CertificateSummary> decode(Decoder&);

}
