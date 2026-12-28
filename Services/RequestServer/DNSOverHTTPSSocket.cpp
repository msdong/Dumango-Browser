/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/AtomicRefCounted.h>
#include <AK/HashMap.h>
#include <AK/Mutex.h>
#include <AK/Queue.h>
#include <AK/WeakPtr.h>
#include <LibCore/EventLoop.h>
#include <LibTLS/CertificateVerification.h>
#include <LibTLS/TLSv12.h>
#include <LibThreading/Thread.h>
#include <RequestServer/CURL.h>
#include <RequestServer/DNSOverHTTPSSocket.h>

namespace RequestServer {

// NB: A DNS message is at most 65535 bytes.
static constexpr size_t maximum_message_size = 65535;
static constexpr long query_timeout_seconds = 10;

struct DNSOverHTTPSSocket::Worker : public AtomicRefCounted<Worker> {
    AK_ALLOC_WITH_KMALLOC;

    ByteString url;
    ByteString resolve_entry;
    ByteString certificate_path;
    NonnullRefPtr<Core::WeakEventLoopReference> event_loop;
    // Answers go to the socket on the event loop's thread, or nowhere once it is gone.
    Function<void(Optional<ByteBuffer>)> deliver;

    Mutex mutex;
    Queue<ByteBuffer> queries;
    bool stopping { false };
    CURLM* multi { nullptr };

    Worker(ByteString url, ByteString resolve_entry, ByteString certificate_path)
        : url(move(url))
        , resolve_entry(move(resolve_entry))
        , certificate_path(move(certificate_path))
        , event_loop(Core::EventLoop::current_weak())
    {
    }

    struct Transfer {
        AK_ALLOC_WITH_KMALLOC;

        ByteBuffer query;
        ByteBuffer answer;
        curl_slist* headers { nullptr };
        curl_slist* resolve { nullptr };
    };

    static size_t write_answer(char* data, size_t size, size_t count, void* user_data)
    {
        auto& transfer = *static_cast<Transfer*>(user_data);
        auto length = size * count;
        if (transfer.answer.size() + length > maximum_message_size || transfer.answer.try_append(data, length).is_error())
            return 0;
        return length;
    }

    void post(Optional<ByteBuffer> answer)
    {
        if (auto loop = event_loop->take(); loop.is_alive()) {
            loop->deferred_invoke([self = NonnullRefPtr { *this }, answer = move(answer)]() mutable {
                if (self->deliver)
                    self->deliver(move(answer));
            });
        }
    }

    void start(CURLM* multi_handle, HashMap<CURL*, NonnullOwnPtr<Transfer>>& transfers, ByteBuffer query)
    {
        auto* easy = curl_easy_init();
        if (!easy) {
            post({});
            return;
        }
        auto transfer = make<Transfer>();
        transfer->query = move(query);
        transfer->headers = curl_slist_append(nullptr, "Content-Type: application/dns-message");
        transfer->headers = curl_slist_append(transfer->headers, "Accept: application/dns-message");
        // NB: The server's name is resolved already, so curl does not ask another resolver for it.
        transfer->resolve = curl_slist_append(nullptr, resolve_entry.characters());

        curl_easy_setopt(easy, CURLOPT_URL, url.characters());
        curl_easy_setopt(easy, CURLOPT_PROTOCOLS_STR, "https");
        curl_easy_setopt(easy, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(easy, CURLOPT_TIMEOUT, query_timeout_seconds);
        curl_easy_setopt(easy, CURLOPT_FOLLOWLOCATION, 0L);
        curl_easy_setopt(easy, CURLOPT_PROXY, "");
        curl_easy_setopt(easy, CURLOPT_HTTP_VERSION, CURL_HTTP_VERSION_2TLS);
        // NB: Queries share one connection where the server multiplexes them.
        curl_easy_setopt(easy, CURLOPT_PIPEWAIT, 1L);
        curl_easy_setopt(easy, CURLOPT_HTTPHEADER, transfer->headers);
        curl_easy_setopt(easy, CURLOPT_RESOLVE, transfer->resolve);
        curl_easy_setopt(easy, CURLOPT_POSTFIELDS, transfer->query.data());
        curl_easy_setopt(easy, CURLOPT_POSTFIELDSIZE, static_cast<long>(transfer->query.size()));
        curl_easy_setopt(easy, CURLOPT_WRITEFUNCTION, write_answer);
        curl_easy_setopt(easy, CURLOPT_WRITEDATA, transfer.ptr());
        if (!certificate_path.is_empty())
            curl_easy_setopt(easy, CURLOPT_CAINFO, certificate_path.characters());
        if (curl_uses_openssl())
            curl_easy_setopt(easy, CURLOPT_SSL_CIPHER_LIST, TLS::cipher_list);
#if defined(AK_OS_WINDOWS)
        // NB: OpenSSL on Windows has no trust store of its own; without the system's, no DNS server could be verified.
        curl_easy_setopt(easy, CURLOPT_SSL_OPTIONS, CURLSSLOPT_NATIVE_CA);
        if (curl_uses_openssl()) {
            curl_easy_setopt(easy, CURLOPT_SSL_CTX_FUNCTION, +[](CURL*, void* ssl_context, void*) -> CURLcode {
                TLS::use_certificate_chain_verification(static_cast<SSL_CTX*>(ssl_context));
                return CURLE_OK;
            });
        }
#endif

        curl_multi_add_handle(multi_handle, easy);
        transfers.set(easy, move(transfer));
    }

    static void finish(CURLM* multi_handle, CURL* easy, Transfer& transfer)
    {
        curl_multi_remove_handle(multi_handle, easy);
        curl_easy_cleanup(easy);
        curl_slist_free_all(transfer.headers);
        curl_slist_free_all(transfer.resolve);
    }

    void run()
    {
        HashMap<CURL*, NonnullOwnPtr<Transfer>> transfers;
        while (true) {
            Vector<ByteBuffer> new_queries;
            {
                MutexLocker locker(mutex);
                if (stopping)
                    break;
                while (!queries.is_empty())
                    new_queries.append(queries.dequeue());
            }
            for (auto& query : new_queries)
                start(multi, transfers, move(query));

            int running = 0;
            curl_multi_perform(multi, &running);

            int remaining = 0;
            while (auto* message = curl_multi_info_read(multi, &remaining)) {
                if (message->msg != CURLMSG_DONE)
                    continue;
                auto* easy = message->easy_handle;
                auto transfer = transfers.take(easy);
                if (!transfer.has_value())
                    continue;
                long status = 0;
                char* content_type = nullptr;
                curl_easy_getinfo(easy, CURLINFO_RESPONSE_CODE, &status);
                curl_easy_getinfo(easy, CURLINFO_CONTENT_TYPE, &content_type);
                auto is_dns_message = content_type && StringView { content_type, strlen(content_type) }.starts_with("application/dns-message"sv, CaseSensitivity::CaseInsensitive);
                if (message->data.result == CURLE_OK && status == 200 && is_dns_message && !(*transfer)->answer.is_empty()) {
                    post(move((*transfer)->answer));
                } else {
                    dbgln("DNS over HTTPS: The query failed (curl {}, status {})", static_cast<int>(message->data.result), status);
                    post({});
                }
                finish(multi, easy, **transfer);
            }

            curl_multi_poll(multi, nullptr, 0, 1000, nullptr);
        }
        for (auto& [easy, transfer] : transfers)
            finish(multi, easy, *transfer);
    }
};

ErrorOr<NonnullOwnPtr<DNSOverHTTPSSocket>> DNSOverHTTPSSocket::connect(Core::SocketAddress const& address, ByteString host, u16 port, ByteString path, ByteString certificate_path)
{
    if (!can_pin_host_in_curl_resolve_list(host))
        return Error::from_string_literal("The DNS server's name cannot be pinned");
    auto address_text = address.type() == Core::SocketAddress::Type::IPv6 ? ByteString::formatted("[{}]", address.ipv6_address()) : ByteString::formatted("{}", address.ipv4_address());
    auto url = ByteString::formatted("https://{}:{}{}", host, port, path);
    auto resolve_entry = ByteString::formatted("{}:{}:{}", host, port, address_text);

    auto worker = adopt_ref(*new Worker(move(url), move(resolve_entry), move(certificate_path)));
    worker->multi = curl_multi_init();
    if (!worker->multi)
        return Error::from_string_literal("Unable to set up DNS over HTTPS");
    auto socket = adopt_own(*new DNSOverHTTPSSocket(worker));
    socket->m_thread = Threading::Thread::construct("DNS over HTTPS"sv, [runner = worker] {
        runner->run();
        return 0;
    });
    socket->m_thread->start();
    return socket;
}

DNSOverHTTPSSocket::DNSOverHTTPSSocket(NonnullRefPtr<Worker> worker)
    : m_worker(move(worker))
{
    m_worker->deliver = [this](Optional<ByteBuffer> answer) { receive_answer(move(answer)); };
}

DNSOverHTTPSSocket::~DNSOverHTTPSSocket()
{
    close();
    if (m_thread && m_thread->needs_to_be_joined())
        (void)m_thread->join();
    curl_multi_cleanup(m_worker->multi);
}

void DNSOverHTTPSSocket::close()
{
    if (m_closed)
        return;
    m_closed = true;
    m_worker->deliver = nullptr;
    {
        MutexLocker locker(m_worker->mutex);
        m_worker->stopping = true;
    }
    curl_multi_wakeup(m_worker->multi);
}

bool DNSOverHTTPSSocket::is_eof() const
{
    return m_closed && m_answers.is_empty();
}

ErrorOr<Bytes> DNSOverHTTPSSocket::read_some(Bytes buffer)
{
    if (m_answers.is_empty()) {
        if (m_closed)
            return buffer.trim(0);
        return Error::from_errno(EAGAIN);
    }
    auto count = min(buffer.size(), m_answers.size());
    m_answers.bytes().trim(count).copy_to(buffer);
    m_answers = TRY(ByteBuffer::copy(m_answers.bytes().slice(count)));
    return buffer.trim(count);
}

// The resolver writes each query with its length in front, as over TCP.
ErrorOr<size_t> DNSOverHTTPSSocket::write_some(ReadonlyBytes bytes)
{
    if (m_closed)
        return Error::from_errno(EPIPE);
    TRY(m_queries.try_append(bytes));
    bool queued = false;
    while (m_queries.size() >= sizeof(u16)) {
        size_t length = (static_cast<size_t>(m_queries[0]) << 8) | m_queries[1];
        if (m_queries.size() < sizeof(u16) + length)
            break;
        auto query = TRY(ByteBuffer::copy(m_queries.bytes().slice(sizeof(u16), length)));
        {
            MutexLocker locker(m_worker->mutex);
            m_worker->queries.enqueue(move(query));
        }
        queued = true;
        m_queries = TRY(ByteBuffer::copy(m_queries.bytes().slice(sizeof(u16) + length)));
    }
    if (queued)
        curl_multi_wakeup(m_worker->multi);
    return bytes.size();
}

// A failed query is left to the resolver, which asks again once its timer runs out.
void DNSOverHTTPSSocket::receive_answer(Optional<ByteBuffer> answer)
{
    if (m_closed || !answer.has_value())
        return;
    u8 length[2] = { static_cast<u8>(answer->size() >> 8), static_cast<u8>(answer->size()) };
    if (m_answers.try_append(length, sizeof(length)).is_error() || m_answers.try_append(answer->bytes()).is_error())
        return;
    if (m_notifications_enabled && on_ready_to_read)
        on_ready_to_read();
}

}
