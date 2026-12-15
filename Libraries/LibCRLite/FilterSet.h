/*
 * Copyright (c) 2026-present, the Dumango developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Array.h>
#include <AK/ByteBuffer.h>
#include <AK/NonnullOwnPtr.h>
#include <AK/Span.h>
#include <AK/Vector.h>
#include <AK/kmalloc.h>
#include <LibCRLite/Export.h>
#include <LibCRLite/Manifest.h>

namespace Core {
class MappedFile;
}

// https://blog.mozilla.org/security/2020/01/09/crlite-part-1-all-web-pki-revocations-compressed/
// Mozilla's CRLite filters hold every revocation of the certificates public authorities issue, compressed so that a
// browser can check them all itself, without asking anyone which sites it visits. The filters are queried right where
// they are mapped, so every network process shares one copy of them.
namespace CRLite {

enum class Status : u8 {
    Good,
    Revoked,
    // The filters know nothing of the issuer, or of the logs the certificate appears in, or are too old.
    Unknown,
};

struct Timestamp {
    Array<u8, 32> log_id;
    u64 milliseconds { 0 };
};

class CRLITE_API FilterSet {
    AK_ALLOC_WITH_KMALLOC;

public:
    // Maps the filters the list in the directory names. Fails if there is no such list or a filter is damaged.
    static ErrorOr<NonnullOwnPtr<FilterSet>> load(StringView directory);
    ~FilterSet();

    // The state of a certificate, given its issuer's SubjectPublicKeyInfo (DER), its serial number (the content of
    // the DER integer) and the timestamps its Certificate Transparency logs gave it.
    Status check(ReadonlyBytes issuer_spki, ReadonlyBytes serial, ReadonlySpan<Timestamp>, UnixDateTime now = UnixDateTime::now()) const;

private:
    FilterSet() = default;

    UnixDateTime m_newest;
    Vector<NonnullOwnPtr<Core::MappedFile>> m_files;
    Vector<void const*> m_filters;
};

// Whether the bytes are a filter this code can query.
CRLITE_API bool is_valid_filter(ReadonlyBytes);

// The bytes Mozilla signs of a Remote Settings changeset.
CRLITE_API ErrorOr<ByteBuffer> signed_payload(ReadonlyBytes changeset);

CRLITE_API Array<u8, 32> sha256(ReadonlyBytes);

}
