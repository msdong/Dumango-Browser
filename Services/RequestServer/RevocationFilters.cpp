/*
 * Copyright (c) 2026-present, the Dumango developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Format.h>
#include <AK/OwnPtr.h>
#include <AK/ScopeGuard.h>
#include <LibCRLite/FilterSet.h>
#include <RequestServer/RevocationFilters.h>
#include <openssl/ct.h>
#include <openssl/x509v3.h>
#include <string.h>

namespace RequestServer {

static OwnPtr<CRLite::FilterSet> s_filters;

void load_revocation_filters(StringView directory)
{
    auto filters = CRLite::FilterSet::load(directory);
    if (filters.is_error()) {
        dbgln("RequestServer: No CRLite filters: {}", filters.error());
        return;
    }
    s_filters = filters.release_value();
}

// CRLite keys a certificate by the content octets of its DER serial number, leading zero included.
static Optional<ByteBuffer> serial_of(X509* certificate)
{
    unsigned char* der = nullptr;
    auto length = i2d_ASN1_INTEGER(X509_get0_serialNumber(certificate), &der);
    ScopeGuard free_der = [&] { OPENSSL_free(der); };
    if (length < 3 || der[0] != 0x02 || der[1] >= 0x80 || der[1] + 2 != length)
        return {};
    auto bytes = ByteBuffer::copy(der + 2, der[1]);
    if (bytes.is_error())
        return {};
    return bytes.release_value();
}

static Optional<ByteBuffer> public_key_of(X509* certificate)
{
    unsigned char* der = nullptr;
    auto length = i2d_X509_PUBKEY(X509_get_X509_PUBKEY(certificate), &der);
    ScopeGuard free_der = [&] { OPENSSL_free(der); };
    if (length <= 0)
        return {};
    auto bytes = ByteBuffer::copy(der, length);
    if (bytes.is_error())
        return {};
    return bytes.release_value();
}

// NB: Only the timestamps embedded in the certificate are read: those of the handshake are not parsed yet while the
//     chain is verified, and nearly every public certificate carries its own.
static Vector<CRLite::Timestamp, 4> timestamps_of(X509* certificate)
{
    Vector<CRLite::Timestamp, 4> timestamps;
    auto* scts = static_cast<STACK_OF(SCT)*>(X509_get_ext_d2i(certificate, NID_ct_precert_scts, nullptr, nullptr));
    ScopeGuard free_scts = [&] { SCT_LIST_free(scts); };
    for (int i = 0; i < sk_SCT_num(scts); ++i) {
        auto const* sct = sk_SCT_value(scts, i);
        unsigned char* log_id = nullptr;
        if (SCT_get0_log_id(sct, &log_id) != 32)
            continue;
        CRLite::Timestamp timestamp;
        memcpy(timestamp.log_id.data(), log_id, 32);
        timestamp.milliseconds = SCT_get_timestamp(sct);
        timestamps.append(timestamp);
    }
    return timestamps;
}

bool passes_revocation_filters(X509_STORE_CTX* context)
{
    if (!s_filters)
        return true;
    auto* chain = X509_STORE_CTX_get0_chain(context);
    if (sk_X509_num(chain) < 2)
        return true;
    auto* leaf = sk_X509_value(chain, 0);
    auto serial = serial_of(leaf);
    auto issuer_key = public_key_of(sk_X509_value(chain, 1));
    if (!serial.has_value() || !issuer_key.has_value())
        return true;

    // NB: Without filters that cover the certificate, the stapled answer of its authority is all there is, as in Firefox.
    if (s_filters->check(*issuer_key, *serial, timestamps_of(leaf)) != CRLite::Status::Revoked)
        return true;
    dbgln("RequestServer: The server's certificate was revoked, say Mozilla's CRLite filters");
    X509_STORE_CTX_set_error(context, X509_V_ERR_CERT_REVOKED);
    return false;
}

}
