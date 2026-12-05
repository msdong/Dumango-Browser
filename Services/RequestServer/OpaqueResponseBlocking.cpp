/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/CharacterTypes.h>
#include <AK/StringBuilder.h>
#include <RequestServer/OpaqueResponseBlocking.h>

namespace RequestServer::OpaqueResponseBlocking {

static Optional<ByteString> header_value(ReadonlySpan<HTTP::Header> headers, StringView name)
{
    Optional<ByteString> value;
    for (auto const& header : headers) {
        if (!header.name.equals_ignoring_ascii_case(name))
            continue;
        if (!value.has_value())
            value = header.value;
        else
            value = ByteString::formatted("{}, {}", *value, header.value);
    }
    return value;
}

static bool is_http_token_code_point(char c)
{
    return is_ascii_alphanumeric(c) || "!#$%&'*+-.^_`|~"sv.contains(c);
}

// https://fetch.spec.whatwg.org/#concept-header-extract-mime-type, reduced to the essence: the last value of
// `Content-Type` that is a MIME type.
Optional<ByteString> mime_type_essence(ReadonlySpan<HTTP::Header> headers)
{
    auto content_type = header_value(headers, "Content-Type"sv);
    if (!content_type.has_value())
        return {};

    Optional<ByteString> essence;
    for (auto value : content_type->split_view(',')) {
        auto type_and_subtype = value.find(';').has_value() ? value.substring_view(0, *value.find(';')) : value;
        type_and_subtype = type_and_subtype.trim_whitespace();
        auto slash = type_and_subtype.find('/');
        if (!slash.has_value())
            continue;
        auto type = type_and_subtype.substring_view(0, *slash);
        auto subtype = type_and_subtype.substring_view(*slash + 1);
        if (type.is_empty() || subtype.is_empty() || !all_of(type, is_http_token_code_point) || !all_of(subtype, is_http_token_code_point))
            continue;
        // NB: `*/*` is no MIME type of a response.
        if (type == "*"sv && subtype == "*"sv)
            continue;
        essence = type_and_subtype.to_ascii_lowercase_string();
    }
    return essence;
}

// https://mimesniff.spec.whatwg.org/#javascript-mime-type
static bool is_javascript_mime_type(StringView essence)
{
    return essence.is_one_of("application/ecmascript"sv, "application/javascript"sv, "application/x-ecmascript"sv,
        "application/x-javascript"sv, "text/ecmascript"sv, "text/javascript"sv, "text/javascript1.0"sv, "text/javascript1.1"sv,
        "text/javascript1.2"sv, "text/javascript1.3"sv, "text/javascript1.4"sv, "text/javascript1.5"sv, "text/jscript"sv,
        "text/livescript"sv, "text/x-ecmascript"sv, "text/x-javascript"sv);
}

static bool is_html_mime_type(StringView essence) { return essence == "text/html"sv; }

// https://mimesniff.spec.whatwg.org/#json-mime-type
static bool is_json_mime_type(StringView essence)
{
    return essence.ends_with("+json"sv) || essence.is_one_of("application/json"sv, "text/json"sv);
}

// https://mimesniff.spec.whatwg.org/#xml-mime-type
static bool is_xml_mime_type(StringView essence)
{
    return essence.ends_with("+xml"sv) || essence.is_one_of("text/xml"sv, "application/xml"sv);
}

static bool is_opaque_safelisted(StringView essence)
{
    return is_javascript_mime_type(essence) || essence.is_one_of("text/css"sv, "image/svg+xml"sv);
}

static bool is_opaque_blocklisted(StringView essence)
{
    return is_html_mime_type(essence) || is_json_mime_type(essence) || is_xml_mime_type(essence);
}

static bool is_opaque_blocklisted_never_sniffed(StringView essence)
{
    static constexpr Array never_sniffed = {
        "application/dash+xml"sv,
        "application/gzip"sv,
        "application/msexcel"sv,
        "application/mspowerpoint"sv,
        "application/msword"sv,
        "application/msword-template"sv,
        "application/pdf"sv,
        "application/vnd.apple.mpegurl"sv,
        "application/vnd.ces-quickpoint"sv,
        "application/vnd.ces-quicksheet"sv,
        "application/vnd.ces-quickword"sv,
        "application/vnd.ms-excel"sv,
        "application/vnd.ms-excel.sheet.macroenabled.12"sv,
        "application/vnd.ms-powerpoint"sv,
        "application/vnd.ms-powerpoint.presentation.macroenabled.12"sv,
        "application/vnd.ms-word"sv,
        "application/vnd.ms-word.document.12"sv,
        "application/vnd.ms-word.document.macroenabled.12"sv,
        "application/vnd.msword"sv,
        "application/vnd.openxmlformats-officedocument.presentationml.presentation"sv,
        "application/vnd.openxmlformats-officedocument.presentationml.template"sv,
        "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet"sv,
        "application/vnd.openxmlformats-officedocument.spreadsheetml.template"sv,
        "application/vnd.openxmlformats-officedocument.wordprocessingml.document"sv,
        "application/vnd.openxmlformats-officedocument.wordprocessingml.template"sv,
        "application/vnd.presentation-openxml"sv,
        "application/vnd.presentation-openxmlm"sv,
        "application/vnd.spreadsheet-openxml"sv,
        "application/vnd.wordprocessing-openxml"sv,
        "application/x-gzip"sv,
        "application/x-protobuf"sv,
        "application/x-protobuffer"sv,
        "application/zip"sv,
        "audio/mpegurl"sv,
        "multipart/byteranges"sv,
        "multipart/signed"sv,
        "text/event-stream"sv,
        "text/csv"sv,
        "text/vtt"sv,
    };
    return any_of(never_sniffed, [&](auto candidate) { return candidate == essence; });
}

// https://fetch.spec.whatwg.org/#determine-nosniff
static bool has_nosniff(ReadonlySpan<HTTP::Header> headers)
{
    auto value = header_value(headers, "X-Content-Type-Options"sv);
    if (!value.has_value())
        return false;
    // NB: Splitting an empty value gives one empty value, never none, so an empty or "," field is simply not nosniff.
    auto field = value->view();
    auto first = field.substring_view(0, field.find(',').value_or(field.length())).trim(" \t"sv);
    return first.equals_ignoring_ascii_case("nosniff"sv);
}

bool is_readable_through_cors(ReadonlySpan<HTTP::Header> headers, Optional<URL::Origin> const& request_origin, bool request_includes_credentials)
{
    // https://fetch.spec.whatwg.org/#concept-cors-check
    auto allow_origin = header_value(headers, "Access-Control-Allow-Origin"sv);
    if (!allow_origin.has_value())
        return false;
    auto origin = StringView { *allow_origin }.trim(" \t"sv);
    if (origin == "*"sv)
        return !request_includes_credentials;
    if (!request_origin.has_value())
        return false;
    auto serialized_origin = request_origin->serialize();
    if (origin != serialized_origin.bytes_as_string_view())
        return false;
    if (!request_includes_credentials)
        return true;
    auto allow_credentials = header_value(headers, "Access-Control-Allow-Credentials"sv);
    return allow_credentials.has_value() && *allow_credentials == "true"sv;
}

bool is_blocked_by_cross_origin_resource_policy(ReadonlySpan<HTTP::Header> headers)
{
    auto policy = header_value(headers, "Cross-Origin-Resource-Policy"sv);
    if (!policy.has_value())
        return false;
    auto value = StringView { *policy }.trim(" \t"sv);
    return value == "same-origin"sv || value == "same-site"sv;
}

Verdict decide_from_headers(ResponseInfo const& response)
{
    // AD-HOC: The client follows redirects itself, so it needs a redirect's status and header fields, but never its body,
    //         which no page can read. A 3xx response without a `Location` is no redirect and goes through ORB as usual.
    if (response.status >= 300 && response.status < 400 && header_value(response.headers, "Location"sv).has_value())
        return Verdict::AllowHeadersOnly;

    // 1. Let mimeType be the result of extracting a MIME type from response's header list.
    auto essence = mime_type_essence(response.headers);
    // 2. Let nosniff be the result of determining nosniff given response's header list.
    auto nosniff = has_nosniff(response.headers);

    // 3. If mimeType is not failure, then:
    if (essence.has_value()) {
        // 1. If mimeType is an opaque-response-safelisted MIME type, then return true.
        if (is_opaque_safelisted(*essence))
            return Verdict::Allow;
        // 2. If mimeType is an opaque-response-blocklisted-never-sniffed MIME type, then return false.
        if (is_opaque_blocklisted_never_sniffed(*essence))
            return Verdict::Block;
        // 3. If response's status is 206 and mimeType is an opaque-response-blocklisted MIME type, then return false.
        if (response.status == 206 && is_opaque_blocklisted(*essence))
            return Verdict::Block;
        // 4. If nosniff is true and mimeType is an opaque-response-blocklisted MIME type or its essence is "text/plain",
        //    then return false.
        if (nosniff && (is_opaque_blocklisted(*essence) || *essence == "text/plain"sv))
            return Verdict::Block;
    }

    // 4. If request's no-cors media request state is "subsequent", then return true.
    if (response.is_subsequent_media_request)
        return Verdict::Allow;

    return Verdict::NeedsBody;
}

static bool starts_with(ReadonlyBytes bytes, ReadonlyBytes prefix)
{
    return bytes.size() >= prefix.size() && bytes.slice(0, prefix.size()) == prefix;
}

static bool starts_with(ReadonlyBytes bytes, StringView prefix)
{
    return starts_with(bytes, prefix.bytes());
}

static bool matches_at(ReadonlyBytes bytes, size_t offset, StringView pattern)
{
    return bytes.size() >= offset + pattern.length() && bytes.slice(offset, pattern.length()) == pattern.bytes();
}

// https://mimesniff.spec.whatwg.org/#image-type-pattern-matching-algorithm
bool is_image(ReadonlyBytes bytes)
{
    static constexpr u8 ico[] = { 0x00, 0x00, 0x01, 0x00 };
    static constexpr u8 cur[] = { 0x00, 0x00, 0x02, 0x00 };
    static constexpr u8 png[] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
    static constexpr u8 jpeg[] = { 0xFF, 0xD8, 0xFF };
    static constexpr u8 jpeg_xl_codestream[] = { 0xFF, 0x0A };
    if (starts_with(bytes, ReadonlyBytes { ico, sizeof(ico) }) || starts_with(bytes, ReadonlyBytes { cur, sizeof(cur) }))
        return true;
    if (starts_with(bytes, "BM"sv) || starts_with(bytes, "GIF87a"sv) || starts_with(bytes, "GIF89a"sv))
        return true;
    if (starts_with(bytes, "RIFF"sv) && matches_at(bytes, 8, "WEBPVP"sv))
        return true;
    if (starts_with(bytes, ReadonlyBytes { png, sizeof(png) }) || starts_with(bytes, ReadonlyBytes { jpeg, sizeof(jpeg) }))
        return true;
    // AD-HOC: JPEG XL, which browsers sniff too.
    if (starts_with(bytes, ReadonlyBytes { jpeg_xl_codestream, sizeof(jpeg_xl_codestream) }) || matches_at(bytes, 4, "JXL \r\n\x87\n"sv))
        return true;
    return false;
}

// https://mimesniff.spec.whatwg.org/#signature-for-mp4
static bool is_iso_base_media_file(ReadonlyBytes bytes)
{
    if (bytes.size() < 12)
        return false;
    u32 box_size = (static_cast<u32>(bytes[0]) << 24) | (static_cast<u32>(bytes[1]) << 16) | (static_cast<u32>(bytes[2]) << 8) | bytes[3];
    if (box_size < 12 || box_size % 4 != 0)
        return false;
    return matches_at(bytes, 4, "ftyp"sv);
}

// https://mimesniff.spec.whatwg.org/#audio-or-video-type-pattern-matching-algorithm
bool is_audio_or_video(ReadonlyBytes bytes)
{
    static constexpr u8 webm[] = { 0x1A, 0x45, 0xDF, 0xA3 };
    if (starts_with(bytes, "FORM"sv) && matches_at(bytes, 8, "AIFF"sv))
        return true;
    if (starts_with(bytes, "ID3"sv) || starts_with(bytes, "OggS\0"sv) || starts_with(bytes, "MThd\0\0\0\x06"sv))
        return true;
    if (starts_with(bytes, "RIFF"sv) && (matches_at(bytes, 8, "AVI "sv) || matches_at(bytes, 8, "WAVE"sv)))
        return true;
    if (starts_with(bytes, ReadonlyBytes { webm, sizeof(webm) }) || starts_with(bytes, "fLaC"sv))
        return true;
    // MP3 without ID3: an MPEG audio frame sync.
    if (bytes.size() >= 4 && bytes[0] == 0xFF && (bytes[1] & 0xE0) == 0xE0 && (bytes[1] & 0x06) != 0 && (bytes[2] & 0xF0) != 0xF0 && (bytes[2] & 0x0C) != 0x0C)
        return true;
    // NB: AVIF and HEIF images are ISO base media files as well.
    return is_iso_base_media_file(bytes);
}

static ReadonlyBytes skip_whitespace(ReadonlyBytes bytes)
{
    size_t index = 0;
    while (index < bytes.size() && (bytes[index] == ' ' || bytes[index] == '\t' || bytes[index] == '\n' || bytes[index] == '\r' || bytes[index] == '\f'))
        ++index;
    return bytes.slice(index);
}

// Prefixes that keep a JSON response from being run as a script, which only data has.
static bool has_json_security_prefix(ReadonlyBytes bytes)
{
    for (auto prefix : { ")]}'"sv, "{}&&"sv, "{} &&"sv, "for(;;);"sv, "while(1);"sv, "while (1);"sv }) {
        if (starts_with(bytes, prefix))
            return true;
    }
    return false;
}

// The start of a JSON object, `{` and a string followed by `:`, which is no valid script.
static bool looks_like_json_object(ReadonlyBytes bytes)
{
    bytes = skip_whitespace(bytes);
    if (bytes.is_empty() || bytes[0] != '{')
        return false;
    bytes = skip_whitespace(bytes.slice(1));
    if (bytes.is_empty() || (bytes[0] != '"' && bytes[0] != '\''))
        return false;
    auto quote = bytes[0];
    for (size_t index = 1; index < bytes.size(); ++index) {
        if (bytes[index] == '\\') {
            ++index;
            continue;
        }
        if (bytes[index] == '\n')
            return false;
        if (bytes[index] == quote) {
            auto rest = skip_whitespace(bytes.slice(index + 1));
            return !rest.is_empty() && rest[0] == ':';
        }
    }
    return false;
}

static bool starts_with_ignoring_case(ReadonlyBytes bytes, StringView prefix)
{
    if (bytes.size() < prefix.length())
        return false;
    return StringView { bytes.slice(0, prefix.length()) }.equals_ignoring_ascii_case(prefix);
}

// https://mimesniff.spec.whatwg.org/#rules-for-identifying-an-unknown-mime-type (the HTML patterns)
static bool looks_like_html(ReadonlyBytes bytes)
{
    bytes = skip_whitespace(bytes);
    for (auto tag : { "<!DOCTYPE HTML"sv, "<HTML"sv, "<HEAD"sv, "<SCRIPT"sv, "<IFRAME"sv, "<H1"sv, "<DIV"sv, "<FONT"sv, "<TABLE"sv, "<A"sv, "<STYLE"sv, "<TITLE"sv, "<B"sv, "<BODY"sv, "<BR"sv, "<P"sv }) {
        if (!starts_with_ignoring_case(bytes, tag) || bytes.size() <= tag.length())
            continue;
        auto next = bytes[tag.length()];
        if (next == ' ' || next == '>')
            return true;
    }
    return starts_with(bytes, "<!--"sv);
}

static bool looks_like_xml(ReadonlyBytes bytes)
{
    return starts_with(skip_whitespace(bytes), "<?xml"sv);
}

Optional<SniffResult> decide_from_first_bytes(ResponseInfo const& response, ReadonlyBytes bytes)
{
    if (bytes.size() < early_sniff_length)
        return {};
    if (is_audio_or_video(bytes) || is_image(bytes))
        return decide_from_body(response, bytes);
    // Steps 10 to 13 need no more of the body.
    auto essence = mime_type_essence(response.headers);
    if (has_nosniff(response.headers) || response.status < 200 || response.status > 299 || !essence.has_value()
        || essence->starts_with("audio/"sv) || essence->starts_with("image/"sv) || essence->starts_with("video/"sv))
        return decide_from_body(response, bytes);
    return {};
}

SniffResult decide_from_body(ResponseInfo const& response, ReadonlyBytes bytes)
{
    auto essence = mime_type_essence(response.headers);
    auto nosniff = has_nosniff(response.headers);

    // 5. If response's status is 206 and validate a partial response given 0 and response returns invalid, then return
    //    false.
    // FIXME: Validate the partial response.

    // 7. If the audio or video type pattern matching algorithm given bytes does not return undefined, then:
    //    AD-HOC: Which element asked for the response is the renderer's word, which RequestServer does not take. Audio
    //            and video are let through as for a media element, and later ranges of the same URL count as
    //            subsequent media requests.
    if (is_audio_or_video(bytes)) {
        if (response.status != 200 && response.status != 206)
            return SniffResult::Block;
        return SniffResult::AllowAsMedia;
    }

    // 9. If the image type pattern matching algorithm given bytes does not return undefined, then return true.
    if (is_image(bytes))
        return SniffResult::Allow;

    // 10. If nosniff is true, then return false.
    if (nosniff)
        return SniffResult::Block;

    // 11. If response's status is not an ok status, then return false.
    if (response.status < 200 || response.status > 299)
        return SniffResult::Block;

    // 12. If mimeType is failure, then return true.
    if (!essence.has_value())
        return SniffResult::Allow;

    // 13. If mimeType's essence starts with "audio/", "image/", or "video/", then return false.
    if (essence->starts_with("audio/"sv) || essence->starts_with("image/"sv) || essence->starts_with("video/"sv))
        return SniffResult::Block;

    // 14. and 15. If response's body parses as JavaScript and does not parse as JSON, then return true.
    // AD-HOC: As Chromium, RequestServer does not parse scripts. It blocks what is data by its first bytes instead: JSON
    //         behind a security prefix or as an object, and HTML, XML and JSON served as such or as plain text. Pages
    //         that serve scripts with a wrong type keep working.
    if (has_json_security_prefix(bytes) || looks_like_json_object(bytes))
        return SniffResult::Block;
    auto is_text_or_data = is_opaque_blocklisted(*essence) || *essence == "text/plain"sv;
    if (is_text_or_data && (looks_like_html(bytes) || looks_like_xml(bytes)))
        return SniffResult::Block;
    if (is_json_mime_type(*essence)) {
        auto rest = skip_whitespace(bytes);
        if (!rest.is_empty() && (rest[0] == '[' || rest[0] == '{' || rest[0] == '"'))
            return SniffResult::Block;
    }
    return SniffResult::Allow;
}

}
