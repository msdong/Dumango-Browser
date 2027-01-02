/*
 * Copyright (c) 2024, Andrew Kaster <andrew@ladybird.org>
 * Copyright (c) 2025, Tim Flynn <trflynn89@ladybird.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Enumerate.h>
#include <AK/Format.h>
#include <AK/ScopeGuard.h>
#include <LibTLS/TLSv12.h>
#include <RequestServer/AIA.h>
#include <RequestServer/CURL.h>
#include <RequestServer/CertificateExceptions.h>
#include <RequestServer/Resolver.h>
#include <RequestServer/RevocationFilters.h>
#include <openssl/ct.h>
#include <openssl/err.h>
#include <openssl/ocsp.h>
#include <openssl/ssl.h>
#include <openssl/x509v3.h>
#include <string.h>

namespace RequestServer {

ErrorOr<void> initialize_libcurl()
{
    auto result = curl_global_init(CURL_GLOBAL_ALL);
    if (result != CURLE_OK) {
        warnln("curl_global_init failed: {}", curl_easy_strerror(result));
        return Error::from_string_literal("Failed to initialize libcurl");
    }
    return {};
}

#ifdef AK_OS_MACOS
// curl parses the system's root certificates for every connection on macOS, because it keeps its store cache off when
// verifying through the system trust APIs, and the parsed store costs about 1 MiB for as long as the connection lives.
// So all connections share one parsed store, replaced as often as curl would replace a store it caches.
static void share_certificate_store(SSL_CTX* ssl_context)
{
    // NB: A custom certificate is only trusted by the handles that set it, so those handles can't share a store.
    if (!default_certificate_path().is_empty())
        return;

    static constexpr auto s_shared_store_lifetime = AK::Duration::from_seconds(24 * 60 * 60);
    static X509_STORE* s_shared_store = nullptr;
    static MonotonicTime s_shared_store_expiry = MonotonicTime::now_coarse();

    auto now = MonotonicTime::now_coarse();
    if (!s_shared_store || now >= s_shared_store_expiry) {
        // NB: curl ignores errors when it loads the store. An empty store stays with this connection only, and the
        //     next connection tries again.
        auto* store = SSL_CTX_get_cert_store(ssl_context);
        if (!store || sk_X509_OBJECT_num(X509_STORE_get0_objects(store)) == 0 || !X509_STORE_up_ref(store))
            return;

        X509_STORE_free(s_shared_store);
        s_shared_store = store;
        s_shared_store_expiry = now + s_shared_store_lifetime;
        return;
    }

    // NB: The SSL_CTX takes over the reference, and frees the store curl just parsed for it.
    if (X509_STORE_up_ref(s_shared_store))
        SSL_CTX_set_cert_store(ssl_context, s_shared_store);
}
#endif

// curl matches the server's certificate against its Common Name when the certificate has no DNS or IP subject
// alternative name. Fail verification of such certificates, so that only subject alternative names identify a server.
static int verify_server_certificate_has_subject_alt_name(int preverify_ok, X509_STORE_CTX* context)
{
    if (!preverify_ok || X509_STORE_CTX_get_error_depth(context) != 0)
        return preverify_ok;

    auto* names = static_cast<GENERAL_NAMES*>(X509_get_ext_d2i(X509_STORE_CTX_get_current_cert(context), NID_subject_alt_name, nullptr, nullptr));
    auto has_host_name = false;
    for (int i = 0; i < sk_GENERAL_NAME_num(names); ++i) {
        auto type = sk_GENERAL_NAME_value(names, i)->type;
        if (type == GEN_DNS || type == GEN_IPADD) {
            has_host_name = true;
            break;
        }
    }
    GENERAL_NAMES_free(names);

    if (!has_host_name) {
        X509_STORE_CTX_set_error(context, X509_V_ERR_HOSTNAME_MISMATCH);
        return 0;
    }
    return passes_revocation_filters(context) ? 1 : 0;
}

// Our SSL context callbacks require OpenSSL's SSL_CTX.
bool curl_uses_openssl()
{
    static auto const uses_openssl = [] {
        auto const* version_info = curl_version_info(CURLVERSION_NOW);
        VERIFY(version_info);
        return version_info->ssl_version && StringView { version_info->ssl_version, strlen(version_info->ssl_version) }.starts_with("OpenSSL/"sv);
    }();
    return uses_openssl;
}

CURLcode configure_certificate_verification(CURL* handle, AIACollector& collector)
{
    // Exceptions may allow another host name, so our OpenSSL verifier must check names instead of curl.
    // Other backends keep curl's host name checks.
    collector.checks_host_name = curl_uses_openssl() && has_any_certificate_exception(collector.host, collector.port);
    if (auto result = curl_easy_setopt(handle, CURLOPT_SSL_CTX_FUNCTION, configure_ssl_context); result != CURLE_OK)
        return result;
    if (auto result = curl_easy_setopt(handle, CURLOPT_SSL_CTX_DATA, &collector); result != CURLE_OK)
        return result;
#if defined(AK_OS_WINDOWS)
    // OpenSSL on Windows has no trust store of its own, so every connection, WebSockets and early connections included,
    // trusts the certificate authorities of the system.
    if (auto result = curl_easy_setopt(handle, CURLOPT_SSL_OPTIONS, CURLSSLOPT_NATIVE_CA); result != CURLE_OK)
        return result;
#endif
    return curl_easy_setopt(handle, CURLOPT_SSL_VERIFYHOST, collector.checks_host_name ? 0L : 2L);
}

// https://www.rfc-editor.org/rfc/rfc6066#section-8
// A server may staple a current answer of its certificate authority to the handshake. One that is valid and says the
// certificate was revoked ends the handshake. Without a stapled answer, or with one that cannot be checked, nothing is
// decided here, as most servers send none and the authorities are moving away from OCSP.
static int check_stapled_revocation_status(SSL* ssl, void*)
{
    unsigned char const* response_bytes = nullptr;
    auto length = SSL_get_tlsext_status_ocsp_resp(ssl, &response_bytes);
    if (length <= 0 || !response_bytes)
        return 1;

    auto* response = d2i_OCSP_RESPONSE(nullptr, &response_bytes, length);
    if (!response)
        return 1;
    ScopeGuard free_response = [&] { OCSP_RESPONSE_free(response); };
    if (OCSP_response_status(response) != OCSP_RESPONSE_STATUS_SUCCESSFUL)
        return 1;
    auto* basic = OCSP_response_get1_basic(response);
    if (!basic)
        return 1;
    ScopeGuard free_basic = [&] { OCSP_BASICRESP_free(basic); };

    auto* chain = SSL_get_peer_cert_chain(ssl);
    auto* leaf = SSL_get0_peer_certificate(ssl);
    if (!chain || !leaf || sk_X509_num(chain) < 2)
        return 1;
    auto* issuer = sk_X509_value(chain, 1);
    auto* store = SSL_CTX_get_cert_store(SSL_get_SSL_CTX(ssl));
    if (OCSP_basic_verify(basic, chain, store, 0) <= 0) {
        ERR_clear_error();
        return 1;
    }

    auto* id = OCSP_cert_to_id(nullptr, leaf, issuer);
    if (!id)
        return 1;
    ScopeGuard free_id = [&] { OCSP_CERTID_free(id); };
    int status = 0;
    int reason = 0;
    ASN1_GENERALIZEDTIME* revoked_at = nullptr;
    ASN1_GENERALIZEDTIME* this_update = nullptr;
    ASN1_GENERALIZEDTIME* next_update = nullptr;
    if (OCSP_resp_find_status(basic, id, &status, &reason, &revoked_at, &this_update, &next_update) != 1)
        return 1;
    if (OCSP_check_validity(this_update, next_update, 5 * 60, -1) != 1) {
        ERR_clear_error();
        return 1;
    }
    if (status == V_OCSP_CERTSTATUS_REVOKED) {
        dbgln("RequestServer: The server's certificate was revoked by its authority");
        return 0;
    }
    return 1;
}

static ByteString s_certificate_transparency_log_list;

void set_certificate_transparency_log_list(ByteString path)
{
    s_certificate_transparency_log_list = move(path);
}

// Names that only a local network knows, whose certificates no public log has.
static bool is_local_host_name(StringView host)
{
    if (host.is_empty() || !host.contains('.') || host.starts_with('['))
        return true;
    if (all_of(host, [](char c) { return is_ascii_digit(c) || c == '.'; }))
        return true;
    for (auto suffix : { ".local"sv, ".lan"sv, ".home"sv, ".home.arpa"sv, ".internal"sv, ".localhost"sv, ".test"sv, ".fritz.box"sv })
        if (host.ends_with(suffix, CaseSensitivity::CaseInsensitive))
            return true;
    return false;
}

// https://www.rfc-editor.org/rfc/rfc6962
// As in Chrome, the certificate of a public site must have been published in at least two of the known Certificate
// Transparency logs, by distinct logs, so that a certificate an authority issued in secret is refused. The handshake
// ends, and curl fails the request like for any other certificate problem.
// Sites of the local network and certificates the user trusts by exception are left alone. An exception is for one
// certificate: any other that the same host and port presents must have been published.
static int check_certificate_transparency(CT_POLICY_EVAL_CTX const* policy_context, STACK_OF(SCT) const* scts, void* argument)
{
    auto const& collector = *static_cast<AIACollector const*>(argument);
    if (is_local_host_name(collector.host))
        return 1;
    if (auto* certificate = CT_POLICY_EVAL_CTX_get0_cert(policy_context); certificate && has_any_certificate_exception(collector.host, collector.port)
        && has_certificate_exception(collector.host, collector.port, certificate_fingerprint(certificate)))
        return 1;

    // NB: OpenSSL misses the timestamps embedded in some certificates, so those are read from the certificate here and
    //     checked against the same logs.
    STACK_OF(SCT)* embedded_scts = nullptr;
    CT_POLICY_EVAL_CTX* embedded_context = nullptr;
    ScopeGuard free_embedded = [&] {
        SCT_LIST_free(embedded_scts);
        CT_POLICY_EVAL_CTX_free(embedded_context);
    };
    if (sk_SCT_num(scts) <= 0) {
        auto* certificate = CT_POLICY_EVAL_CTX_get0_cert(policy_context);
        auto* issuer = CT_POLICY_EVAL_CTX_get0_issuer(policy_context);
        embedded_scts = certificate ? static_cast<STACK_OF(SCT)*>(X509_get_ext_d2i(certificate, NID_ct_precert_scts, nullptr, nullptr)) : nullptr;
        embedded_context = CT_POLICY_EVAL_CTX_new();
        if (embedded_scts && embedded_context && issuer
            && CT_POLICY_EVAL_CTX_set1_cert(embedded_context, certificate) == 1
            && CT_POLICY_EVAL_CTX_set1_issuer(embedded_context, issuer) == 1) {
            CT_POLICY_EVAL_CTX_set_shared_CTLOG_STORE(embedded_context, const_cast<CTLOG_STORE*>(CT_POLICY_EVAL_CTX_get0_log_store(policy_context)));
            CT_POLICY_EVAL_CTX_set_time(embedded_context, CT_POLICY_EVAL_CTX_get_time(policy_context));
            for (int i = 0; i < sk_SCT_num(embedded_scts); ++i)
                SCT_set_source(sk_SCT_value(embedded_scts, i), SCT_SOURCE_X509V3_EXTENSION);
            if (SCT_LIST_validate(embedded_scts, embedded_context) < 0)
                ERR_clear_error();
            scts = embedded_scts;
        }
    }

    Vector<ByteBuffer, 4> logs;
    for (int i = 0; i < sk_SCT_num(scts); ++i) {
        auto const* sct = sk_SCT_value(scts, i);
        if (SCT_get_validation_status(sct) != SCT_VALIDATION_STATUS_VALID)
            continue;
        unsigned char* log_id = nullptr;
        auto length = SCT_get0_log_id(sct, &log_id);
        auto id = ByteBuffer::copy(ReadonlyBytes { log_id, length });
        if (id.is_error() || logs.contains_slow(id.value()))
            continue;
        logs.append(id.release_value());
    }
    if (logs.size() >= 2)
        return 1;
    dbgln("RequestServer: The certificate of {} appears in {} known Certificate Transparency logs", collector.host, logs.size());
    // NB: curl judges by the first error, and OpenSSL's own names only a callback that failed, which reads like a broken
    //     handshake.
    ERR_raise(ERR_LIB_SSL, SSL_R_CERTIFICATE_VERIFY_FAILED);
    return 0;
}

CURLcode configure_ssl_context(CURL*, [[maybe_unused]] void* ssl_context, [[maybe_unused]] void* aia_collector)
{
    [[maybe_unused]] auto const uses_openssl = curl_uses_openssl();

#if defined(SSL_OP_IGNORE_UNEXPECTED_EOF)
    // Some HTTPS servers, including the Python server used by WPT, close the connection without sending the
    // mandatory TLS close-notify alert. Other browsers treat such a post-handshake transport EOF as a clean TLS EOF
    // for compatibility. Do the same while leaving curl responsible for detecting incomplete HTTP framing.
    if (uses_openssl)
        SSL_CTX_set_options(static_cast<SSL_CTX*>(ssl_context), SSL_OP_IGNORE_UNEXPECTED_EOF);
#endif

    if (uses_openssl && SSL_CTX_set_cipher_list(static_cast<SSL_CTX*>(ssl_context), TLS::cipher_list) != 1)
        return CURLE_SSL_CIPHER;

    // Ask the server for a stapled answer of its certificate authority, and refuse a certificate it says was revoked.
    if (uses_openssl) {
        auto* context = static_cast<SSL_CTX*>(ssl_context);
        SSL_CTX_set_tlsext_status_type(context, TLSEXT_STATUSTYPE_ocsp);
        SSL_CTX_set_tlsext_status_cb(context, check_stapled_revocation_status);
    }

    if (uses_openssl && aia_collector && !s_certificate_transparency_log_list.is_empty()) {
        auto* context = static_cast<SSL_CTX*>(ssl_context);
        if (SSL_CTX_set_ctlog_list_file(context, s_certificate_transparency_log_list.characters()) == 1)
            SSL_CTX_set_ct_validation_callback(context, check_certificate_transparency, aia_collector);
        else
            ERR_clear_error();
    }

    // Keep curl's verify mode. Since 8.24 it is SSL_VERIFY_PEER, which ends the handshake at a certificate that fails;
    // before, curl checked the verification result once the handshake was done.
    if (uses_openssl) {
        auto* context = static_cast<SSL_CTX*>(ssl_context);
        SSL_CTX_set_verify(context, SSL_CTX_get_verify_mode(context), verify_server_certificate_has_subject_alt_name);
    }

    // Offer only modern key exchange groups, with key shares for the two X25519 based groups. Some CDNs reject
    // requests that have a browser User-Agent and the TLS fingerprint of a default OpenSSL client. OpenSSL older than
    // 3.5 does not understand this syntax. It rejects the list and keeps its default groups.
    if (uses_openssl) {
        char groups[] = "*X25519MLKEM768:*X25519:P-256:P-384";
        if (SSL_CTX_set1_groups_list(static_cast<SSL_CTX*>(ssl_context), groups) != 1)
            ERR_clear_error();
    }

#ifdef AK_OS_MACOS
    if (uses_openssl)
        share_certificate_store(static_cast<SSL_CTX*>(ssl_context));
#endif
    // curl keeps one SSL context callback per handle, and AIA has to run against the same SSL_CTX configured above. So
    // both are applied here. The collector arrives as CURLOPT_SSL_CTX_DATA and is null on handles lacking AIA state.
    // NB: On macOS, curl uses SecTrust only if OpenSSL has not already verified the certificate.
    if (uses_openssl && aia_collector)
        apply_aia_verification(static_cast<SSL_CTX*>(ssl_context), *static_cast<AIACollector*>(aia_collector));

    return CURLE_OK;
}

bool can_pin_host_in_curl_resolve_list(StringView host)
{
    return !host.is_empty() && host[0] != '-' && host[0] != '+';
}

ByteString build_curl_resolve_list(DNS::LookupResult const& dns_result, StringView host, u16 port)
{
    StringBuilder resolve_opt_builder;
    resolve_opt_builder.appendff("{}:{}:", host, port);

    for (auto const& [i, addr] : enumerate(dns_result.cached_addresses())) {
        auto formatted_address = addr.visit(
            [&](IPv4Address const& ipv4) { return ipv4.to_byte_string(); },
            [&](IPv6Address const& ipv6) { return MUST(ipv6.to_string()).to_byte_string(); });

        if (i > 0)
            resolve_opt_builder.append(',');
        resolve_opt_builder.append(formatted_address);
    }

    dbgln_if(REQUESTSERVER_DEBUG, "RequestServer: Resolve list: {}", resolve_opt_builder.string_view());
    return resolve_opt_builder.to_byte_string();
}

Optional<ByteString> build_curl_connect_to_entry(DNS::LookupResult const& dns_result, StringView host, u16 port, u32 address_index)
{
    auto addresses = dns_result.cached_addresses();
    if (addresses.size() < 2)
        return {};

    auto formatted_address = addresses[address_index % addresses.size()].visit(
        [&](IPv4Address const& ipv4) { return ipv4.to_byte_string(); },
        // CURLOPT_CONNECT_TO, unlike CURLOPT_RESOLVE, parses its host field, so an IPv6 address has to be bracketed
        // for its colons not to read as a port separator.
        [&](IPv6Address const& ipv6) { return ByteString::formatted("[{}]", MUST(ipv6.to_string())); });

    auto entry = ByteString::formatted("{}:{}:{}:{}", host, port, formatted_address, port);
    dbgln_if(REQUESTSERVER_DEBUG, "RequestServer: Connect-to entry: {}", entry);

    return entry;
}

Requests::NetworkError curl_code_to_network_error(int code)
{
    switch (code) {
    case CURLE_COULDNT_RESOLVE_HOST:
        return Requests::NetworkError::UnableToResolveHost;
    case CURLE_COULDNT_RESOLVE_PROXY:
        return Requests::NetworkError::UnableToResolveProxy;
    case CURLE_COULDNT_CONNECT:
        return Requests::NetworkError::UnableToConnect;
    case CURLE_OPERATION_TIMEDOUT:
        return Requests::NetworkError::TimeoutReached;
    case CURLE_TOO_MANY_REDIRECTS:
        return Requests::NetworkError::TooManyRedirects;
    case CURLE_SSL_CONNECT_ERROR:
        return Requests::NetworkError::SSLHandshakeFailed;
    case CURLE_PEER_FAILED_VERIFICATION:
        return Requests::NetworkError::SSLVerificationFailed;
    case CURLE_URL_MALFORMAT:
        return Requests::NetworkError::MalformedUrl;
    case CURLE_PARTIAL_FILE:
        return Requests::NetworkError::IncompleteContent;
    case CURLE_BAD_CONTENT_ENCODING:
        return Requests::NetworkError::InvalidContentEncoding;
    default:
        return Requests::NetworkError::Unknown;
    }
}

}
