/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibTest/TestCase.h>
#include <LibURL/Parser.h>
#include <RequestServer/OpaqueResponseBlocking.h>

using namespace RequestServer::OpaqueResponseBlocking;

static Verdict headers_verdict(u32 status, Vector<HTTP::Header> const& headers, bool subsequent_media = false)
{
    return decide_from_headers({ .status = status, .headers = headers, .is_subsequent_media_request = subsequent_media });
}

static SniffResult body_verdict(u32 status, Vector<HTTP::Header> const& headers, StringView body)
{
    return decide_from_body({ .status = status, .headers = headers }, body.bytes());
}

static HTTP::Header content_type(StringView value)
{
    return { "Content-Type"sv, value };
}

TEST_CASE(mime_type_essence)
{
    EXPECT_EQ(mime_type_essence(Vector { content_type("Text/HTML; charset=utf-8"sv) }), "text/html"sv);
    EXPECT_EQ(mime_type_essence(Vector { content_type("text/html, application/json"sv) }), "application/json"sv);
    EXPECT_EQ(mime_type_essence(Vector { content_type("application/json, */*"sv) }), "application/json"sv);
    EXPECT(!mime_type_essence(Vector { content_type("nonsense"sv) }).has_value());
    EXPECT(!mime_type_essence(Vector<HTTP::Header> {}).has_value());
}

TEST_CASE(scripts_and_style_sheets_are_allowed_by_their_type)
{
    EXPECT_EQ(headers_verdict(200, { content_type("text/javascript"sv) }), Verdict::Allow);
    EXPECT_EQ(headers_verdict(200, { content_type("application/x-javascript; charset=utf-8"sv) }), Verdict::Allow);
    EXPECT_EQ(headers_verdict(200, { content_type("text/css"sv) }), Verdict::Allow);
    EXPECT_EQ(headers_verdict(200, { content_type("image/svg+xml"sv) }), Verdict::Allow);
}

TEST_CASE(documents_that_are_never_embedded_are_blocked)
{
    EXPECT_EQ(headers_verdict(200, { content_type("application/pdf"sv) }), Verdict::Block);
    EXPECT_EQ(headers_verdict(200, { content_type("application/zip"sv) }), Verdict::Block);
    EXPECT_EQ(headers_verdict(200, { content_type("text/csv"sv) }), Verdict::Block);
    EXPECT_EQ(headers_verdict(206, { content_type("text/html"sv) }), Verdict::Block);
    EXPECT_EQ(headers_verdict(200, { content_type("application/json"sv), { "X-Content-Type-Options"sv, "nosniff"sv } }), Verdict::Block);
    EXPECT_EQ(headers_verdict(200, { content_type("text/plain"sv), { "X-Content-Type-Options"sv, "NoSniff, foo"sv } }), Verdict::Block);
}

TEST_CASE(other_responses_need_their_first_bytes)
{
    EXPECT_EQ(headers_verdict(200, { content_type("text/html"sv) }), Verdict::NeedsBody);
    EXPECT_EQ(headers_verdict(200, { content_type("image/png"sv) }), Verdict::NeedsBody);
    EXPECT_EQ(headers_verdict(200, {}), Verdict::NeedsBody);
    EXPECT_EQ(headers_verdict(206, { content_type("video/mp4"sv) }, true), Verdict::Allow);
}

TEST_CASE(redirects_reach_the_client_without_their_body)
{
    EXPECT_EQ(headers_verdict(302, { content_type("text/html"sv), { "Location"sv, "/elsewhere"sv } }), Verdict::AllowHeadersOnly);
    EXPECT_EQ(headers_verdict(308, { { "Location"sv, "https://example.com/"sv } }), Verdict::AllowHeadersOnly);
    // A 3xx response without a Location is no redirect, and its body is protected like any other.
    EXPECT_EQ(headers_verdict(300, { content_type("application/pdf"sv) }), Verdict::Block);
    EXPECT_EQ(headers_verdict(300, { content_type("text/html"sv) }), Verdict::NeedsBody);
}

TEST_CASE(empty_or_odd_x_content_type_options_fields)
{
    // An empty field once made the decision read the first of no values.
    EXPECT_EQ(headers_verdict(200, { content_type("text/plain"sv), { "X-Content-Type-Options"sv, ""sv } }), Verdict::NeedsBody);
    EXPECT_EQ(headers_verdict(200, { content_type("text/plain"sv), { "X-Content-Type-Options"sv, ","sv } }), Verdict::NeedsBody);
    EXPECT_EQ(headers_verdict(200, { content_type("text/plain"sv), { "X-Content-Type-Options"sv, "  "sv } }), Verdict::NeedsBody);
    EXPECT_EQ(headers_verdict(200, { content_type("text/plain"sv), { "X-Content-Type-Options"sv, " NoSniff , other"sv } }), Verdict::Block);
    EXPECT_EQ(headers_verdict(200, { content_type("text/plain"sv), { "X-Content-Type-Options"sv, ", nosniff"sv } }), Verdict::NeedsBody);
}

TEST_CASE(images_and_media_are_allowed_by_their_bytes)
{
    EXPECT_EQ(body_verdict(200, { content_type("text/html"sv) }, "GIF89a\x01\x00"sv), SniffResult::Allow);
    EXPECT_EQ(body_verdict(200, { content_type("image/png"sv) }, "\x89PNG\r\n\x1a\n...."sv), SniffResult::Allow);
    EXPECT_EQ(body_verdict(200, { content_type("image/jpeg"sv), { "X-Content-Type-Options"sv, "nosniff"sv } }, "\xff\xd8\xff\xe0"sv), SniffResult::Allow);
    EXPECT_EQ(body_verdict(200, { content_type("image/webp"sv) }, "RIFF\x10\x00\x00\x00WEBPVP8 "sv), SniffResult::Allow);
    EXPECT_EQ(body_verdict(206, { content_type("video/webm"sv) }, "\x1a\x45\xdf\xa3...."sv), SniffResult::AllowAsMedia);
    EXPECT_EQ(body_verdict(200, { content_type("video/mp4"sv) }, "\x00\x00\x00\x20" "ftypisom\x00\x00\x02\x00"sv), SniffResult::AllowAsMedia);
    EXPECT_EQ(body_verdict(200, { content_type("audio/mpeg"sv) }, "ID3\x04\x00"sv), SniffResult::AllowAsMedia);
    EXPECT_EQ(body_verdict(404, { content_type("audio/mpeg"sv) }, "ID3\x04\x00"sv), SniffResult::Block);
}

TEST_CASE(data_is_blocked_by_its_bytes)
{
    EXPECT_EQ(body_verdict(200, { content_type("text/html"sv) }, "<!DOCTYPE html><html><body>secret"sv), SniffResult::Block);
    EXPECT_EQ(body_verdict(200, { content_type("text/plain"sv) }, "  <html lang=de>"sv), SniffResult::Block);
    EXPECT_EQ(body_verdict(200, { content_type("application/xml"sv) }, "<?xml version=\"1.0\"?><a/>"sv), SniffResult::Block);
    EXPECT_EQ(body_verdict(200, { content_type("application/json"sv) }, "{\"token\": \"secret\"}"sv), SniffResult::Block);
    EXPECT_EQ(body_verdict(200, { content_type("application/json"sv) }, "[1, 2, 3]"sv), SniffResult::Block);
    EXPECT_EQ(body_verdict(200, { content_type("application/octet-stream"sv) }, ")]}'\n{\"a\":1}"sv), SniffResult::Block);
    EXPECT_EQ(body_verdict(200, { content_type("text/javascript-ish"sv) }, "for(;;);{\"a\":1}"sv), SniffResult::Block);
    EXPECT_EQ(body_verdict(500, { content_type("text/html"sv) }, "oops"sv), SniffResult::Block);
    EXPECT_EQ(body_verdict(200, { content_type("image/png"sv) }, "not a png"sv), SniffResult::Block);
    EXPECT_EQ(body_verdict(200, { content_type("text/html"sv), { "X-Content-Type-Options"sv, "nosniff"sv } }, "var a = 1;"sv), SniffResult::Block);
}

TEST_CASE(scripts_with_a_wrong_type_keep_working)
{
    EXPECT_EQ(body_verdict(200, { content_type("text/html"sv) }, "var x = 1; document.write('<p>');"sv), SniffResult::Allow);
    EXPECT_EQ(body_verdict(200, { content_type("application/json"sv) }, "callback({\"a\": 1});"sv), SniffResult::Allow);
    EXPECT_EQ(body_verdict(200, { content_type("text/plain"sv) }, "(function(){})();"sv), SniffResult::Allow);
    EXPECT_EQ(body_verdict(200, {}, "{ let a = 1; }"sv), SniffResult::Allow);
    EXPECT_EQ(body_verdict(200, { content_type("font/woff2"sv) }, "wOF2\x00\x01"sv), SniffResult::Allow);
}

TEST_CASE(cors_lets_the_requesting_origin_read)
{
    auto origin = URL::Parser::basic_parse("https://example.com"sv)->origin();
    auto other = URL::Parser::basic_parse("https://evil.example"sv)->origin();
    Vector<HTTP::Header> wildcard { { "Access-Control-Allow-Origin"sv, "*"sv } };
    Vector<HTTP::Header> exact { { "Access-Control-Allow-Origin"sv, "https://example.com"sv } };
    Vector<HTTP::Header> exact_with_credentials { { "Access-Control-Allow-Origin"sv, "https://example.com"sv }, { "Access-Control-Allow-Credentials"sv, "true"sv } };

    EXPECT(is_readable_through_cors(wildcard, {}, false));
    EXPECT(!is_readable_through_cors(wildcard, origin, true));
    EXPECT(is_readable_through_cors(exact, origin, false));
    EXPECT(!is_readable_through_cors(exact, origin, true));
    EXPECT(is_readable_through_cors(exact_with_credentials, origin, true));
    EXPECT(!is_readable_through_cors(exact, other, false));
    EXPECT(!is_readable_through_cors(exact, {}, false));
    EXPECT(!is_readable_through_cors(Vector<HTTP::Header> {}, origin, false));
}

TEST_CASE(cross_origin_resource_policy)
{
    EXPECT(is_blocked_by_cross_origin_resource_policy(Vector<HTTP::Header> { { "Cross-Origin-Resource-Policy"sv, "same-site"sv } }));
    EXPECT(is_blocked_by_cross_origin_resource_policy(Vector<HTTP::Header> { { "Cross-Origin-Resource-Policy"sv, " same-origin "sv } }));
    EXPECT(!is_blocked_by_cross_origin_resource_policy(Vector<HTTP::Header> { { "Cross-Origin-Resource-Policy"sv, "cross-origin"sv } }));
    EXPECT(!is_blocked_by_cross_origin_resource_policy(Vector<HTTP::Header> {}));
}

TEST_CASE(first_bytes_decide_when_nothing_later_could_change_the_decision)
{
    auto early = [](u32 status, Vector<HTTP::Header> const& headers, StringView bytes) {
        return decide_from_first_bytes({ .status = status, .headers = headers }, bytes.bytes());
    };
    // Too few bytes for any signature.
    EXPECT(!early(200, { content_type("application/octet-stream"sv) }, "abcdefghij"sv).has_value());
    // nosniff, a status that is not ok, or an image type without image bytes settle it.
    EXPECT(early(200, { content_type("application/octet-stream"sv), { "X-Content-Type-Options"sv, "nosniff"sv } }, "abcdefghijklmnop"sv) == SniffResult::Block);
    EXPECT(early(404, { content_type("text/html"sv) }, "<!DOCTYPE html><html>"sv) == SniffResult::Block);
    EXPECT(early(200, { content_type("image/png"sv) }, "not an image at all"sv) == SniffResult::Block);
    EXPECT(early(200, { content_type("text/html"sv) }, "GIF89a\x01\x00\x01\x00\x00\x00\x00\x00\x00\x00"sv) == SniffResult::Allow);
    // Data needs more bytes to be told from a script.
    EXPECT(!early(200, { content_type("text/html"sv) }, "<!DOCTYPE html><html>"sv).has_value());
    EXPECT(!early(200, { content_type("application/json"sv) }, "{\"token\": \"abcdef\"}"sv).has_value());
}
