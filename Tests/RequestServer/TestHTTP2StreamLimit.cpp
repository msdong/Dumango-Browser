/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "HTTP2Frames.h"

#include <AK/Time.h>
#include <AK/Vector.h>
#include <LibTest/TestCase.h>
#include <LibThreading/Thread.h>
#include <RequestServer/CURL.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

namespace {

using namespace HTTP2Frames;

// A cleartext HTTP/2 server that allows few streams, and says so only once the client's first burst has ended.
class StreamLimitServer {
public:
    static constexpr size_t max_streams = 10;

    StreamLimitServer()
    {
        m_listen_fd = ::socket(AF_INET, SOCK_STREAM, 0);
        VERIFY(m_listen_fd >= 0);
        sockaddr_in address {};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        VERIFY(::bind(m_listen_fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0);
        VERIFY(::listen(m_listen_fd, 8) == 0);
        socklen_t length = sizeof(address);
        VERIFY(::getsockname(m_listen_fd, reinterpret_cast<sockaddr*>(&address), &length) == 0);
        m_port = ntohs(address.sin_port);

        m_thread = Threading::Thread::construct("StreamLimit"sv, [this] {
            serve();
            return static_cast<intptr_t>(0);
        });
        m_thread->start();
    }

    ~StreamLimitServer() { ::close(m_listen_fd); }

    void join() { (void)m_thread->join(); }
    u16 port() const { return m_port; }
    size_t first_burst() const { return m_first_burst; }
    size_t requests() const { return m_requests; }

private:
    static bool wait_readable(int fd, int timeout_ms)
    {
        pollfd fds { fd, POLLIN, 0 };
        return ::poll(&fds, 1, timeout_ms) > 0;
    }

    void serve()
    {
        if (!wait_readable(m_listen_fd, 10'000))
            return;
        auto fd = ::accept(m_listen_fd, nullptr, nullptr);
        if (fd < 0)
            return;

        FrameReader reader;
        Vector<u32> open_streams;
        bool sent_settings = false;
        while (true) {
            // Silence for this long means that the client waits for the server.
            if (!wait_readable(fd, sent_settings ? 10'000 : 500)) {
                if (sent_settings || open_streams.is_empty())
                    break;
                m_first_burst = open_streams.size();
                ByteBuffer settings;
                u8 const limit[] = { 0, 3, 0, 0, 0, max_streams };
                append_frame(settings, frame_type_settings, 0, 0, limit);
                append_frame(settings, frame_type_settings, flag_ack, 0, {});
                VERIFY(::write(fd, settings.data(), settings.size()) == static_cast<ssize_t>(settings.size()));
                sent_settings = true;
            } else {
                u8 chunk[4096];
                auto count = ::read(fd, chunk, sizeof(chunk));
                if (count <= 0)
                    break;
                reader.append({ chunk, static_cast<size_t>(count) });
                reader.for_each_new_frame([&](u8 type, u8, u32 stream_id) {
                    if (type == frame_type_headers) {
                        open_streams.append(stream_id);
                        ++m_requests;
                    }
                });
            }

            if (!sent_settings)
                continue;
            ByteBuffer responses;
            for (auto stream_id : open_streams) {
                u8 const status_ok = 0x88; // ":status: 200", from the static table.
                append_frame(responses, frame_type_headers, flag_end_headers | flag_end_stream, stream_id, { &status_ok, 1 });
            }
            open_streams.clear();
            if (!responses.is_empty())
                VERIFY(::write(fd, responses.data(), responses.size()) == static_cast<ssize_t>(responses.size()));
        }
        ::close(fd);
    }

    size_t m_first_burst { 0 };
    size_t m_requests { 0 };
    int m_listen_fd { -1 };
    u16 m_port { 0 };
    RefPtr<Threading::Thread> m_thread;
};

}

// Some servers allow few streams, and end the connection when the first requests exceed a limit that the client could not
// know yet. So only a few requests go out before the server's SETTINGS arrive; the others follow on the same connection.
TEST_CASE(a_burst_of_requests_waits_for_the_stream_limit_of_a_new_connection)
{
    MUST(RequestServer::initialize_libcurl());

    static constexpr size_t request_count = 30;
    StreamLimitServer server;
    auto url = ByteString::formatted("http://127.0.0.1:{}/", server.port());

    auto* multi = curl_multi_init();
    VERIFY(multi);
    curl_multi_setopt(multi, CURLMOPT_MAX_HOST_CONNECTIONS, 1L);
    Vector<CURL*> transfers;
    for (size_t i = 0; i < request_count; ++i) {
        auto* easy = curl_easy_init();
        VERIFY(easy);
        curl_easy_setopt(easy, CURLOPT_URL, url.characters());
        curl_easy_setopt(easy, CURLOPT_NOPROXY, "*");
        curl_easy_setopt(easy, CURLOPT_HTTP_VERSION, CURL_HTTP_VERSION_2_PRIOR_KNOWLEDGE);
        curl_easy_setopt(easy, CURLOPT_PIPEWAIT, 1L);
        curl_easy_setopt(easy, CURLOPT_TIMEOUT, 20L);
        curl_multi_add_handle(multi, easy);
        transfers.append(easy);
    }

    size_t succeeded = 0;
    size_t completed = 0;
    auto deadline = MonotonicTime::now() + AK::Duration::from_seconds(25);
    while (completed < request_count && MonotonicTime::now() < deadline) {
        int running = 0;
        VERIFY(curl_multi_perform(multi, &running) == CURLM_OK);
        int remaining = 0;
        while (auto* message = curl_multi_info_read(multi, &remaining)) {
            if (message->msg != CURLMSG_DONE)
                continue;
            ++completed;
            long status = 0;
            curl_easy_getinfo(message->easy_handle, CURLINFO_RESPONSE_CODE, &status);
            if (message->data.result == CURLE_OK && status == 200)
                ++succeeded;
        }
        if (completed < request_count)
            VERIFY(curl_multi_poll(multi, nullptr, 0, 100, nullptr) == CURLM_OK);
    }

    for (auto* easy : transfers) {
        curl_multi_remove_handle(multi, easy);
        curl_easy_cleanup(easy);
    }
    curl_multi_cleanup(multi);
    server.join();

    EXPECT_EQ(succeeded, request_count);
    EXPECT_EQ(server.requests(), request_count);
    EXPECT(server.first_burst() > 0);
    EXPECT(server.first_burst() <= StreamLimitServer::max_streams);
}
