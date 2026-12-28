/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "HTTP2Frames.h"
#include "RequestServerHarness.h"

#include <LibTest/TestCase.h>
#include <LibThreading/Thread.h>
#include <RequestServer/CertificateExceptions.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <openssl/ssl.h>
#include <openssl/x509v3.h>
#include <signal.h>
#include <sys/socket.h>
#include <unistd.h>

namespace {

using namespace HTTP2Frames;
using namespace RequestServerHarness;

// An HTTP/2 server that answers the first request with a cookie and part of a body, and then gives up the connection the
// way a server does that considers its limit of streams exceeded.
class GoAwayServer {
public:
    GoAwayServer()
    {
        signal(SIGPIPE, SIG_IGN);
        create_certificate();
        SSL_CTX_set_alpn_select_cb(m_context, [](SSL*, unsigned char const** out, unsigned char* out_length, unsigned char const*, unsigned, void*) {
            *out = reinterpret_cast<unsigned char const*>("h2");
            *out_length = 2;
            return SSL_TLSEXT_ERR_OK; }, nullptr);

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
        RequestServer::add_certificate_exception("127.0.0.1"sv, m_port, m_fingerprint);

        m_thread = Threading::Thread::construct("GoAwayServer"sv, [this] {
            serve();
            return static_cast<intptr_t>(0);
        });
        m_thread->start();
    }

    ~GoAwayServer()
    {
        ::shutdown(m_listen_fd, SHUT_RDWR);
        (void)m_thread->join();
        ::close(m_listen_fd);
        SSL_CTX_free(m_context);
    }

    URL::URL url() const { return URL::Parser::basic_parse(ByteString::formatted("https://127.0.0.1:{}/", m_port)).release_value(); }

private:
    void create_certificate()
    {
        m_context = SSL_CTX_new(TLS_server_method());
        auto* key = EVP_EC_gen("P-256");
        auto* certificate = X509_new();
        VERIFY(m_context && key && certificate);
        X509_set_version(certificate, X509_VERSION_3);
        ASN1_INTEGER_set(X509_get_serialNumber(certificate), 1);
        X509_gmtime_adj(X509_getm_notBefore(certificate), -3600);
        X509_gmtime_adj(X509_getm_notAfter(certificate), 3600);
        X509_set_pubkey(certificate, key);
        auto* name = X509_get_subject_name(certificate);
        X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_ASC, reinterpret_cast<unsigned char const*>("127.0.0.1"), -1, -1, 0);
        X509_set_issuer_name(certificate, name);
        auto* alternative_name = X509V3_EXT_conf_nid(nullptr, nullptr, NID_subject_alt_name, "IP:127.0.0.1");
        X509_add_ext(certificate, alternative_name, -1);
        X509_EXTENSION_free(alternative_name);
        VERIFY(X509_sign(certificate, key, EVP_sha256()) > 0);
        VERIFY(SSL_CTX_use_certificate(m_context, certificate) == 1);
        VERIFY(SSL_CTX_use_PrivateKey(m_context, key) == 1);
        m_fingerprint = RequestServer::certificate_fingerprint(certificate);
        X509_free(certificate);
        EVP_PKEY_free(key);
    }

    void serve()
    {
        auto fd = ::accept(m_listen_fd, nullptr, nullptr);
        if (fd < 0)
            return;
        timeval timeout { 10, 0 };
        VERIFY(::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) == 0);

        auto* ssl = SSL_new(m_context);
        SSL_set_fd(ssl, fd);
        if (SSL_accept(ssl) == 1) {
            FrameReader reader;
            bool has_request = false;
            while (!has_request) {
                u8 chunk[4096];
                auto count = SSL_read(ssl, chunk, sizeof(chunk));
                if (count <= 0)
                    break;
                reader.append({ chunk, static_cast<size_t>(count) });
                reader.for_each_new_frame([&](u8 type, u8, u32) { has_request |= type == frame_type_headers; });
            }

            ByteBuffer response;
            append_frame(response, frame_type_settings, 0, 0, {});
            append_frame(response, frame_type_settings, flag_ack, 0, {});
            ByteBuffer block;
            block.append(0x88); // ":status: 200", from the static table.
            append_literal_field(block, "set-cookie"sv, "session=fresh"sv);
            append_frame(response, frame_type_headers, flag_end_headers, 1, block);
            append_frame(response, frame_type_data, 0, 1, "partial"sv.bytes());
            // NB: One write, so that the client learns of the end while it handles the body.
            u8 const stream_closed[] = { 0, 0, 0, 5 };
            append_frame(response, frame_type_rst_stream, 0, 1, stream_closed);
            u8 const last_stream_1_protocol_error[] = { 0, 0, 0, 1, 0, 0, 0, 1 };
            append_frame(response, frame_type_goaway, 0, 0, last_stream_1_protocol_error);
            (void)SSL_write(ssl, response.data(), static_cast<int>(response.size()));
            SSL_shutdown(ssl);

            // NB: Closing a socket with unread data resets the connection, which can drop the response on its way.
            u8 rest[4096];
            while (::recv(fd, rest, sizeof(rest), 0) > 0) { }
        }
        SSL_free(ssl);
        ::close(fd);
    }

    SSL_CTX* m_context { nullptr };
    ByteString m_fingerprint;
    int m_listen_fd { -1 };
    u16 m_port { 0 };
    RefPtr<Threading::Thread> m_thread;
};

}

// The browser may still be storing the cookies of a response when its connection breaks off and the request goes out again.
// The late acknowledgement must not count as misbehavior: that ended the whole process, and with it every request of the
// site.
TEST_CASE(acknowledgement_for_a_response_given_up_on_is_ignored)
{
    TestServer server;
    TestControlConnection control { server };
    TestConnection connection { server };
    GoAwayServer http_server;

    connection.start_request(0, http_server.url());
    auto cookie_request = control.take_cookie_request();
    control.retrieve_http_cookie(connection.client_id(), 0, RequestServer::RequestType::Fetch, cookie_request->cookie_request_id());

    auto storage_request = control.wait_for_storage_request(server.event_loop);
    EXPECT_EQ(storage_request->cookies().size(), 1u);

    auto retry = control.wait_for_cookie_request(server.event_loop);
    EXPECT_EQ(retry->request_id(), 0u);
    EXPECT_NE(retry->cookie_request_id(), cookie_request->cookie_request_id());

    control.stored_response_cookies_and_hsts_policy(connection.client_id(), 0, storage_request->store_request_id());
    EXPECT(control.is_open());
}
