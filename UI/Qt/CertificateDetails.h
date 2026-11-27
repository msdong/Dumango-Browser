/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/kmalloc.h>
#include <LibRequests/CertificateSummary.h>

#include <QWidget>

namespace Ladybird {

// The certificate a site presented: whether it is valid, who it was issued to and by, how long it is valid, the names it
// is valid for, and its fingerprint, to compare with the one the site's owner gives.
class CertificateDetails final : public QWidget {
public:
    AK_ALLOC_WITH_KMALLOC;

    CertificateDetails(QWidget* parent, Requests::CertificateSummary const&);

    // The fingerprint in the form browsers show, as colon-separated pairs of upper-case hex digits.
    static QString formatted_fingerprint(StringView fingerprint);
};

}
