/*
 * Copyright (c) 2026-present, the Dumango developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/HashMap.h>
#include <AK/Vector.h>
#include <LibCrypto/OpenSSL.h>
#include <RequestServer/PreloadedIntermediates.h>

#include <openssl/x509.h>
#include <openssl/x509v3.h>

namespace RequestServer {

// How many issuers above a certificate a chain is built through at most, as OpenSSL's default depth allows.
static constexpr size_t max_issuer_depth = 8;

namespace {

struct Entry {
    size_t offset { 0 };
    size_t length { 0 };
    Optional<Crypto::OpenSSL_X509> certificate;
};

struct Bundle {
    ReadonlyBytes bytes;
    bool indexed { false };
    // The entries by the hash of their subject name, which is what a certificate names its issuer by.
    HashMap<unsigned long, Vector<size_t>> entries_by_subject;
    Vector<Entry> entries;
};

}

static Bundle& bundle()
{
    static Bundle bundle;
    return bundle;
}

void set_preloaded_intermediates(ReadonlyBytes bytes)
{
    auto& state = bundle();
    state = {};
    state.bytes = bytes;
}

// NB: The index keeps offsets only, so the bundle stays in its mapping and only the few issuers a verification asks for
//     are held parsed.
static void index_bundle(Bundle& state)
{
    state.indexed = true;
    auto const* start = state.bytes.data();
    auto const* cursor = start;
    auto const* end = start + state.bytes.size();
    while (cursor < end) {
        auto const* certificate_start = cursor;
        auto* certificate = d2i_X509(nullptr, &cursor, static_cast<long>(end - cursor));
        if (!certificate || cursor <= certificate_start)
            break;
        auto hash = X509_NAME_hash_ex(X509_get_subject_name(certificate), nullptr, nullptr, nullptr);
        X509_free(certificate);
        state.entries_by_subject.ensure(hash).append(state.entries.size());
        state.entries.append({ static_cast<size_t>(certificate_start - start), static_cast<size_t>(cursor - certificate_start), {} });
    }
}

static X509* parsed_entry(Bundle& state, Entry& entry)
{
    if (!entry.certificate.has_value()) {
        auto const* cursor = state.bytes.data() + entry.offset;
        auto certificate = Crypto::OpenSSL_X509::wrap(d2i_X509(nullptr, &cursor, static_cast<long>(entry.length)));
        if (certificate.is_error())
            return nullptr;
        entry.certificate = certificate.release_value();
    }
    return entry.certificate->ptr();
}

static bool stack_contains(STACK_OF(X509)* certificates, X509* certificate)
{
    for (int i = 0; i < sk_X509_num(certificates); ++i) {
        if (X509_cmp(sk_X509_value(certificates, i), certificate) == 0)
            return true;
    }
    return false;
}

static bool is_self_issued(X509* certificate)
{
    return X509_check_issued(certificate, certificate) == X509_V_OK;
}

void add_preloaded_issuers(STACK_OF(X509)* untrusted, X509* leaf, int server_certificate_count)
{
    auto& state = bundle();
    if (!untrusted || !leaf || state.bytes.is_empty())
        return;
    if (!state.indexed)
        index_bundle(state);

    Vector<X509*> issued { leaf };
    for (int i = 0; i < sk_X509_num(untrusted); ++i)
        issued.append(sk_X509_value(untrusted, i));

    Vector<X509*> found;
    for (size_t depth = 0; depth < max_issuer_depth && !issued.is_empty(); ++depth) {
        Vector<X509*> next;
        for (auto* certificate : issued) {
            // A self-issued certificate is a root or a cross-certificate's own subject, which nothing above extends.
            if (is_self_issued(certificate))
                continue;
            auto hash = X509_NAME_hash_ex(X509_get_issuer_name(certificate), nullptr, nullptr, nullptr);
            auto indices = state.entries_by_subject.get(hash);
            if (!indices.has_value())
                continue;
            for (auto index : *indices) {
                auto* candidate = parsed_entry(state, state.entries[index]);
                if (!candidate || X509_check_issued(candidate, certificate) != X509_V_OK)
                    continue;
                if (found.contains_slow(candidate) || stack_contains(untrusted, candidate))
                    continue;
                found.append(candidate);
                next.append(candidate);
            }
        }
        issued = move(next);
    }

    // NB: OpenSSL takes the first issuer it finds and does not come back for another one. So what the server sent goes
    //     first: a preloaded certificate for the same intermediate may lead to another root, which the system may lack.
    //     The preloaded ones go before what was fetched over AIA, and before a root the server sent along, which for a
    //     new hierarchy is a self-signed one that no store trusts yet.
    int position = 0;
    while (position < min(server_certificate_count, sk_X509_num(untrusted)) && !is_self_issued(sk_X509_value(untrusted, position)))
        ++position;
    for (auto* certificate : found)
        sk_X509_insert(untrusted, certificate, position++);
}

}
