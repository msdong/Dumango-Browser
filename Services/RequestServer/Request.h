/*
 * Copyright (c) 2025-2026, Tim Flynn <trflynn89@ladybird.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibRequests/NetworkUsage.h>

#include <AK/ByteBuffer.h>
#include <AK/ByteString.h>
#include <AK/Function.h>
#include <AK/HashTable.h>
#include <AK/MemoryStream.h>
#include <AK/Optional.h>
#include <AK/RefPtr.h>
#include <AK/Time.h>
#include <LibCore/Forward.h>
#include <LibCore/Timer.h>
#include <LibDNS/Resolver.h>
#include <LibHTTP/Cache/CacheMode.h>
#include <LibHTTP/Cache/CacheRequest.h>
#include <LibHTTP/Cookie/Cookie.h>
#include <LibHTTP/Cookie/IncludeCredentials.h>
#include <LibHTTP/Cookie/ParsedCookie.h>
#include <LibHTTP/ClearSiteData.h>
#include <LibHTTP/HSTS/ParsedHSTSPolicy.h>
#include <LibHTTP/HeaderList.h>
#include <LibHTTP/NetworkIsolationKey.h>
#include <LibHTTP/Proxy.h>
#include <LibIPC/File.h>
#include <LibRequests/ExportedRequest.h>
#include <LibRequests/NetworkError.h>
#include <LibRequests/RequestTimingInfo.h>
#include <LibRequests/RequestTransferLease.h>
#include <LibURL/URL.h>
#include <RequestServer/AlternativeServices.h>
#include <RequestServer/CacheLevel.h>
#include <RequestServer/Forward.h>
#include <RequestServer/RequestPipe.h>
#include <RequestServer/RequestType.h>
#include <RequestServer/ResponseProtection.h>

struct curl_slist;

namespace RequestServer {

class AIACollector;

class Request final : public HTTP::CacheRequest {
public:
    AK_ALLOC_WITH_KMALLOC;

    static NonnullOwnPtr<Request> fetch(
        u64 request_id,
        Optional<HTTP::DiskCache&> disk_cache,
        Optional<HTTP::NetworkIsolationKey> network_isolation_key,
        HTTP::CacheMode cache_mode,
        ConnectionFromClient& client,
        void* curl_multi,
        Resolver& resolver,
        URL::URL url,
        ByteString method,
        NonnullRefPtr<HTTP::HeaderList> request_headers,
        ByteBuffer request_body,
        HTTP::Cookie::IncludeCredentials include_credentials,
        HTTP::Cookie::SameSiteContext,
        Optional<Requests::RequestTransferLeaseKey>,
        Optional<u32> address_selection_hint,
        bool notify_on_cache_miss);

    static NonnullOwnPtr<Request> connect(
        u64 request_id,
        ConnectionFromClient& client,
        void* curl_multi,
        Resolver& resolver,
        URL::URL url,
        CacheLevel cache_level);

    static NonnullOwnPtr<Request> revalidate(
        u64 request_id,
        Optional<HTTP::DiskCache&> disk_cache,
        HTTP::NetworkIsolationKey network_isolation_key,
        ConnectionFromClient& client,
        void* curl_multi,
        Resolver& resolver,
        URL::URL url,
        ByteString method,
        NonnullRefPtr<HTTP::HeaderList> request_headers,
        ByteBuffer request_body,
        HTTP::Cookie::IncludeCredentials include_credentials,
        HTTP::Cookie::SameSiteContext);

    static NonnullOwnPtr<Request> import(
        u64 request_id,
        Optional<HTTP::DiskCache&> disk_cache,
        ConnectionFromClient& client,
        Resolver& resolver,
        Requests::ExportedRequest,
        Optional<Requests::RequestTransferLeaseKey>);

    virtual ~Request() override;

    // Hands the response over to another RequestServer. The body keeps flowing into the response pipe, and the outcome
    // goes to the status socket instead of to a client. The exporting client is told the request was transferred.
    ErrorOr<Requests::ExportedRequest> export_response();

    static void set_performance_monitor_enabled(bool);
    static Vector<Requests::NetworkUsage> take_network_usage();
    static void add_network_usage(Requests::NetworkUsage const&);
    void set_performance_origin(int client_id, u64 page_id);
    void sample_network_usage();

    u64 request_id() const { return m_request_id; }
    RequestType type() const { return m_type; }
    URL::URL const& url() const { return m_url; }
    bool is_complete() const { return m_state == State::Complete || m_state == State::Error; }
    bool has_transfer_lease() const { return m_transfer_lease.has_value(); }
    Optional<Requests::RequestTransferLeaseKey> const& transfer_lease() const { return m_transfer_lease; }

    ErrorOr<void> transfer_to_client(ConnectionFromClient&, u64 request_id, Optional<Requests::RequestTransferLeaseKey>);
    void release_transfer_lease() { m_transfer_lease.clear(); }
    // The client was bound to another site, or the request's transfer lease ended.
    void response_protection_may_have_changed(Badge<ConnectionFromClient>);

    // Bound cache-holder inactivity, background-revalidation inactivity and total cache wait. Tests shorten these
    // limits.
    static void set_wait_for_cache_timeout(AK::Duration);
    static void set_maximum_wait_for_cache(AK::Duration);
    static void set_revalidation_stall_timeout(AK::Duration);

    virtual void notify_request_unblocked(Badge<HTTP::DiskCache>) override;
    virtual Optional<MonotonicTime> last_activity_time() const override { return m_last_activity_time; }
    bool notify_retrieved_http_cookie(Badge<ControlConnectionFromClient>, u64 cookie_request_id, StringView cookie);
    bool notify_stored_response_cookies_and_hsts_policy(Badge<ControlConnectionFromClient>, u64 store_request_id);
    void notify_fetch_complete(Badge<ConnectionFromClient>, int result_code);
    void notify_fetch_complete_in_site_multi(Badge<SiteCurlMulti>, int result_code);

    // Tells the client how much of the request body has been sent.
    void did_send_request_body_bytes(u64 bytes_sent);
    void retry_after_aia(Badge<ConnectionFromClient>);
    AIACollector* aia_collector() const { return m_aia_collector.ptr(); }

private:
    struct TransferredBodyFile {
        TransferredBodyFile() = default;
        ~TransferredBodyFile();

        TransferredBodyFile(TransferredBodyFile const&) = delete;
        TransferredBodyFile& operator=(TransferredBodyFile const&) = delete;

        int fd { -1 };
        u64 offset { 0 };
        u64 size { 0 };
    };

    enum class State : u8 {
        Init,              // Decide whether to service this request from cache or the network.
        ReadCache,         // Read the cached response from disk.
        WaitForCache,      // Wait for an existing cache entry to complete before proceeding.
        FailedCacheOnly,   // An only-if-cached request failed to find a cache entry.
        ServeSubstitution, // Serve content from a local file substitution.
        DNSLookup,         // Resolve the URL's host.
        RetrieveCookie,    // Retrieve cookies from the UI process.
        Connect,           // Issue a network request to connect to the URL.
        Fetch,             // Issue a network request to fetch the URL.
        WaitForAIA,        // Wait for an AIA intermediate-certificate fetch to complete, then retry the fetch.
        ReadImported,      // Read the response another RequestServer is streaming to this one.
        Complete,          // Finalize the request with the client.
        Error,             // Any error occured during the request's lifetime.
    };

    static constexpr StringView state_name(State state)
    {
        switch (state) {
        case State::Init:
            return "Init"sv;
        case State::ReadCache:
            return "ReadCache"sv;
        case State::WaitForCache:
            return "WaitForCache"sv;
        case State::WaitForAIA:
            return "WaitForAIA"sv;
        case State::ReadImported:
            return "ReadImported"sv;
        case State::FailedCacheOnly:
            return "FailedCacheOnly"sv;
        case State::ServeSubstitution:
            return "ServeSubstitution"sv;
        case State::DNSLookup:
            return "DNSLookup"sv;
        case State::RetrieveCookie:
            return "RetrieveCookie"sv;
        case State::Connect:
            return "Connect"sv;
        case State::Fetch:
            return "Fetch"sv;
        case State::Complete:
            return "Complete"sv;
        case State::Error:
            return "Error"sv;
        }
        VERIFY_NOT_REACHED();
    }

    Request(
        u64 request_id,
        RequestType type,
        Optional<HTTP::DiskCache&> disk_cache,
        Optional<HTTP::NetworkIsolationKey> network_isolation_key,
        HTTP::CacheMode cache_mode,
        ConnectionFromClient& client,
        void* curl_multi,
        Resolver& resolver,
        URL::URL url,
        ByteString method,
        NonnullRefPtr<HTTP::HeaderList> request_headers,
        ByteBuffer request_body,
        HTTP::Cookie::IncludeCredentials include_credentials,
        HTTP::Cookie::SameSiteContext,
        Optional<Requests::RequestTransferLeaseKey> = {});

    Request(
        u64 request_id,
        ConnectionFromClient& client,
        void* curl_multi,
        Resolver& resolver,
        URL::URL url);

    void transition_to_state(State);
    void process();

    void handle_initial_state();
    void handle_read_cache_state();
    void handle_wait_for_cache_state();
    void wait_for_cache_timed_out();
    void handle_failed_cache_only_state();
    void handle_serve_substitution_state();
    void handle_dns_lookup_state();
    void continue_after_dns_lookup();
    Optional<HTTP::Proxy> proxy_for_curl() const;
    void pin_proxy_tunnel_to_checked_address(StringView host, u16 port);
    void set_curl_resolve_list(Optional<ByteString> host_entry);
    StringView connect_host() const;
    void reset_for_retry();
    void update_alternative_services();
    bool should_retry_without_alternative_service(int curl_result_code) const;
    bool should_retry_after_http2_connection_error(int curl_result_code) const;
    bool should_retry_after_handshake_failure(int curl_result_code) const;
    u16 connect_port() const;
    void handle_retrieve_cookie_state();
    bool configure_certificate_verification();
    bool may_rely_on_certificate_exception() const;
    void handle_connect_state();
    void handle_fetch_state();
    void handle_read_imported_state();
    void read_imported_body();
    void read_imported_status();
    void complete_import_if_finished();
    void write_export_result();
    void importer_went_away();
    void handle_complete_state();
    void handle_error_state();

    static size_t on_header_received(void* buffer, size_t size, size_t nmemb, void* user_data);
    static size_t on_data_received(void* buffer, size_t size, size_t nmemb, void* user_data);

    // A state change or response bytes from the network count as progress, and a request waiting on the cache entry
    // this request holds open judges by it whether this request has stalled.
    void mark_activity() { m_last_activity_time = MonotonicTime::now(); }

    ErrorOr<void> detach_curl_handle_from_multi();
    ErrorOr<void> free_curl_structs();
    ErrorOr<void> inform_client_request_started();
    bool should_retry_after_fetching_aia_intermediate(int curl_result_code) const;
    void start_aia_fetch_and_retry();
    ErrorOr<void> send_request_pipe_to_client();
    ErrorOr<void> send_transferred_body_file_to_client();
    void transfer_headers_to_client_if_needed();

    // The cookies and HSTS policy of a network response are stored by the UI process before the client learns about the
    // response, so that the client can never observe the response without its cookies. Returns true if the response has
    // to wait for that, in which case the continuation runs once the UI process has stored them.
    bool defer_until_response_cookies_and_hsts_policy_are_stored(Function<void()> continuation);
    void request_response_storage(ControlConnectionFromClient&);
    void handle_fetch_complete(int result_code);
    void send_headers_to_client();
    ErrorOr<void> write_queued_bytes_without_blocking();
    void write_to_disk_cache(ReadonlyBytes);

    enum class DiskCacheEntryOutcome : u8 {
        Complete,
        Incomplete,
    };
    void close_disk_cache_entry(DiskCacheEntryOutcome);

    virtual bool is_revalidation_request() const override;
    ErrorOr<void> revalidation_failed();

    bool is_cache_only_request() const;

    bool delivers_response_to_client() const { return m_type == RequestType::Fetch || m_type == RequestType::Imported; }

    u32 acquire_status_code() const;
    Requests::RequestTimingInfo acquire_timing_info() const;

    Requests::NetworkUsage m_performance_origin;
    u64 m_performance_generation { 0 };
    u64 m_sampled_download_bytes { 0 };
    u64 m_sampled_upload_bytes { 0 };

    u64 m_request_id { 0 };
    Optional<u64> m_cookie_request_id;
    bool m_appended_cookie_header { false };

    enum class ResponseStorageState : u8 {
        NotStarted,
        Pending,
        Done,
    };
    ResponseStorageState m_response_storage_state { ResponseStorageState::NotStarted };
    Optional<u64> m_response_storage_request_id;
    Function<void()> m_response_storage_continuation;
    struct PendingResponseStorage {
        Vector<HTTP::Cookie::ParsedCookie> cookies;
        Optional<HTTP::HSTS::ParsedHSTSPolicy> hsts_policy;
        HTTP::ClearSiteDataTypes clear_site_data { HTTP::ClearSiteDataTypes::None };
    };
    Optional<PendingResponseStorage> m_pending_response_storage;
    RequestType m_type { RequestType::Fetch };
    State m_state { State::Init };

    Optional<HTTP::Cookie::PartitionContext> cookie_partition_context() const
    {
        if (!m_network_isolation_key.has_value())
            return {};
        return HTTP::Cookie::PartitionContext { m_network_isolation_key->top_level_site, m_network_isolation_key->has_cross_site_ancestor };
    }

    Optional<HTTP::NetworkIsolationKey> m_network_isolation_key;

    // A request without a disk cache partition never uses the disk cache.
    Optional<HTTP::DiskCache&> m_disk_cache;
    Optional<Utf16String> m_disk_cache_partition;
    HTTP::CacheMode m_cache_mode { HTTP::CacheMode::Default };
    ConnectionFromClient* m_client { nullptr };

    void* m_curl_multi_handle { nullptr };
    // The multi of this request's network partition while its easy handle is in it, and the multi of its client to
    // fall back to once it leaves.
    void* m_site_curl_multi_handle { nullptr };
    void* m_client_curl_multi_handle { nullptr };
    int m_site_curl_multi_client_id { 0 };
    void* m_curl_easy_handle { nullptr };
    bool m_curl_easy_handle_is_in_multi { false };
    Vector<curl_slist*> m_curl_string_lists;

    RefPtr<AIACollector> m_aia_collector;
    size_t m_aia_fetch_count { 0 };
    bool m_notify_on_cache_miss { false };
    bool m_informed_client_requires_network { false };
    bool m_informed_client_request_started { false };
    bool m_cache_entry_was_revalidated { false };
    Optional<int> m_curl_result_code;

    NonnullRefPtr<Resolver> m_resolver;
    RefPtr<DNS::LookupResult const> m_dns_result;
    bool m_proxy_host_resolved { false };
    Optional<HTTP::Proxy> m_resolved_proxy;
    Optional<HTTP::Proxy> m_proxy;
    CacheLevel m_connect_cache_level { CacheLevel::ResolveOnly };

    URL::URL m_url;
    ByteString m_method;

    UnixDateTime m_request_start_time { UnixDateTime::now() };
    MonotonicTime m_last_activity_time { MonotonicTime::now() };
    NonnullRefPtr<HTTP::HeaderList> m_request_headers;
    ByteBuffer m_request_body;
    u64 m_reported_request_body_bytes { 0 };
    Optional<MonotonicTime> m_last_request_body_report_time;

    HTTP::Cookie::IncludeCredentials m_include_credentials { HTTP::Cookie::IncludeCredentials::Yes };
    HTTP::Cookie::SameSiteContext m_same_site_context;

    Optional<AlternativeService> m_alternative_service;
    bool m_alternative_services_disabled { false };

    Optional<u32> m_status_code;
    Optional<String> m_reason_phrase;
    ByteString m_http_version;

    NonnullRefPtr<HTTP::HeaderList> m_response_headers;
    // Cache the first spelling of each header name to avoid repeated HeaderList searches.
    HashTable<ByteString, CaseInsensitiveASCIIStringTraits> m_received_response_header_names;
    bool m_sent_response_headers_to_client { false };
    // Whether libcurl has delivered the whole header block of the final (non-interim) response.
    bool m_received_final_response_headers { false };

    // Opaque-response blocking, see OpaqueResponseBlocking.h.
    enum class OpaqueResponseState : u8 {
        Undecided,
        WaitingForBody,
        Allowed,
        Blocked,
        // The status and all header fields reach the client, the body does not: a redirect, whose body no page reads.
        HeadersOnly,
    };
    OpaqueResponseState m_opaque_response_state { OpaqueResponseState::Undecided };
    bool m_delivered_response_headers { false };
    // MIME sniffing of a navigation reads at most this many bytes. https://mimesniff.spec.whatwg.org/#reading-the-resource-header
    static constexpr size_t navigation_sniff_length = 1445;
    ResponseProtection response_protection() const;
    void decide_opaque_response_from_headers();
    void decide_opaque_response_from_body(ReadonlyBytes);
    void deliver_response_headers();
    bool response_body_is_blocked() const { return m_opaque_response_state == OpaqueResponseState::Blocked || m_opaque_response_state == OpaqueResponseState::HeadersOnly; }
    // A blocked response whose header fields the client needs as they are: a redirect's, or a CORS preflight's.
    bool blocked_response_keeps_header_fields() const { return m_opaque_response_state == OpaqueResponseState::HeadersOnly || m_method == "OPTIONS"sv; }
    bool response_body_is_held() const;
    Optional<size_t> response_body_bytes_the_client_may_take() const;
    bool deliver_cached_body_under_protection();

    // The rest of a cached body that reaches the client through its pipe, read from the cache file a piece at a time as
    // the client takes it, so that a large one never sits in memory as a whole, and a held one is not read at all.
    OwnPtr<Core::File> m_cached_body_reader;
    u64 m_cached_body_bytes_left { 0 };
    static constexpr size_t cached_body_chunk_size = 256 * KiB;
    bool has_unread_cached_body() const { return m_cached_body_bytes_left > 0; }
    ErrorOr<bool> read_next_cached_body_chunk();
    void forget_unread_cached_body();

    AllocatingMemoryStream m_response_buffer;
    RefPtr<Core::Notifier> m_client_writer_notifier;
    RefPtr<Core::Timer> m_wait_for_cache_timer;
    Optional<MonotonicTime> m_started_waiting_for_cache_at;
    Optional<RequestPipe> m_client_request_pipe;
    Optional<TransferredBodyFile> m_transferred_body_file;
    size_t m_bytes_transferred_to_client { 0 };

    Optional<Requests::NetworkError> m_network_error;
    bool m_content_decoding_disabled { false };
    u8 m_http2_connection_error_retries { 0 };
    bool m_retried_after_handshake_failure { false };
    // The connection pool of this request's network partition, while its easy handle uses it.

    Optional<u32> m_address_selection_hint;

    Optional<Requests::RequestTransferLeaseKey> m_transfer_lease;
    RefPtr<ConnectionFromClient> m_network_connection_keep_alive;

    struct Export {
        AK_MAKE_NONCOPYABLE(Export);

    public:
        Export() = default;
        Export(Export&&);
        Export& operator=(Export&&);
        ~Export();
        void close();

        int status_fd { -1 };
        RefPtr<Core::Notifier> notifier;
    };
    Optional<Export> m_export;

    struct Import {
        AK_MAKE_NONCOPYABLE(Import);

    public:
        Import() = default;
        Import(Import&&);
        Import& operator=(Import&&);
        ~Import();

        int body_fd { -1 };
        int status_fd { -1 };
        RefPtr<Core::Notifier> body_notifier;
        RefPtr<Core::Notifier> status_notifier;
        bool body_ended { false };
        bool may_rely_on_certificate_exception { false };
        ByteBuffer status_bytes;
        Optional<Requests::RequestTimingInfo> timing_info;
        Optional<Requests::NetworkError> network_error;
    };
    Optional<Import> m_import;
};

}
