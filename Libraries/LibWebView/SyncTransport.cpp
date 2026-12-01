/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Base64.h>
#include <AK/HashTable.h>
#include <AK/LexicalPath.h>
#include <AK/RefCounted.h>
#include <AK/StringBuilder.h>
#include <LibCore/Directory.h>
#include <LibCore/File.h>
#include <LibCore/System.h>
#include <LibCore/Timer.h>
#include <LibFileSystem/FileSystem.h>
#include <LibHTTP/HeaderList.h>
#include <LibRequests/Request.h>
#include <LibRequests/RequestClient.h>
#include <LibURL/Parser.h>
#include <LibWebView/Application.h>
#include <LibWebView/Sync.h>
#include <LibWebView/SyncTransport.h>

namespace WebView::Sync {

static constexpr size_t MAXIMUM_FILE_SIZE = 256 * 1024 * 1024;
static constexpr auto DEVICES_DIRECTORY = "devices"sv;
static constexpr auto DEVICE_FILE_EXTENSION = ".dsync"sv;

static TransportError error(StringView message)
{
    return { MUST(String::from_utf8(message)) };
}

static TransportError error(StringView message, Error const& cause)
{
    return { MUST(String::formatted("{} ({})", message, cause)) };
}

// A device file's name is its device's id; any other file in devices/ is not the browser's and is left alone.
static Optional<String> device_id_of_file(StringView name)
{
    if (!name.ends_with(DEVICE_FILE_EXTENSION))
        return {};
    auto id = name.substring_view(0, name.length() - DEVICE_FILE_EXTENSION.length());
    if (!is_valid_device_id(id))
        return {};
    return MUST(String::from_utf8(id));
}

// What the transport is asked for is sync.json or a device's file, and nothing outside its directory.
static bool is_allowed_name(StringView name)
{
    if (name == "sync.json"sv)
        return true;
    if (!name.starts_with("devices/"sv))
        return false;
    return device_id_of_file(name.substring_view(8)).has_value();
}

class FolderTransport final : public Transport {
public:
    AK_ALLOC_WITH_KMALLOC;

    explicit FolderTransport(ByteString folder)
        : m_root(LexicalPath::join(folder, DIRECTORY_NAME).string())
        , m_folder(move(folder))
    {
    }

    virtual void prepare(Function<void(Optional<TransportError>)> on_done) override
    {
        if (!FileSystem::is_directory(m_folder)) {
            on_done(error("Den gewählten Ordner gibt es nicht."sv));
            return;
        }
        if (auto result = Core::Directory::create(LexicalPath::join(m_root, DEVICES_DIRECTORY), Core::Directory::CreateDirectories::Yes, 0700); result.is_error()) {
            on_done(error("Im gewählten Ordner kann nichts angelegt werden."sv, result.error()));
            return;
        }
        on_done({});
    }

    virtual void read(StringView name, Function<void(TransportResult<Optional<ByteBuffer>>)> on_done) override
    {
        if (!is_allowed_name(name)) {
            on_done(error("Ungültiger Dateiname."sv));
            return;
        }
        auto path = LexicalPath::join(m_root, name).string();
        if (!FileSystem::exists(path)) {
            on_done(Optional<ByteBuffer> {});
            return;
        }
        auto contents = [&]() -> ErrorOr<ByteBuffer> {
            auto file = TRY(Core::File::open(path, Core::File::OpenMode::Read));
            if (TRY(file->size()) > MAXIMUM_FILE_SIZE)
                return Error::from_string_literal("The file is too large");
            return file->read_until_eof();
        }();
        if (contents.is_error()) {
            on_done(error("Eine Sync-Datei ist nicht lesbar."sv, contents.error()));
            return;
        }
        on_done(Optional<ByteBuffer> { contents.release_value() });
    }

    virtual void write(StringView name, ByteBuffer contents, Function<void(Optional<TransportError>)> on_done) override
    {
        if (!is_allowed_name(name)) {
            on_done(error("Ungültiger Dateiname."sv));
            return;
        }
        // NB: The file is written beside its place and then moved there, so that no device, and no program that syncs
        //     the folder, ever sees half of it.
        auto path = LexicalPath::join(m_root, name).string();
        auto temporary_path = ByteString::formatted("{}.part", path);
        auto result = [&]() -> ErrorOr<void> {
            {
                auto file = TRY(Core::File::open(temporary_path, Core::File::OpenMode::Write | Core::File::OpenMode::Truncate, 0600));
                TRY(file->write_until_depleted(contents));
            }
            TRY(FileSystem::move_file(path, temporary_path));
            return {};
        }();
        if (result.is_error()) {
            (void)FileSystem::remove(temporary_path, FileSystem::RecursionMode::Disallowed);
            on_done(error("In den Sync-Ordner kann nicht geschrieben werden."sv, result.error()));
            return;
        }
        on_done({});
    }

    virtual void list_devices(Function<void(TransportResult<HashMap<String, String>>)> on_done) override
    {
        HashMap<String, String> devices;
        auto directory = LexicalPath::join(m_root, DEVICES_DIRECTORY).string();
        auto result = Core::Directory::for_each_entry(directory, Core::DirIterator::SkipDots, [&](auto const& entry, auto const&) -> ErrorOr<IterationDecision> {
            auto id = device_id_of_file(entry.name);
            if (!id.has_value())
                return IterationDecision::Continue;
            // NB: The files of a folder are read every time, which costs little, so they need no tag.
            devices.set(*id, String {});
            return IterationDecision::Continue;
        });
        if (result.is_error()) {
            on_done(error("Der Sync-Ordner ist nicht lesbar."sv, result.error()));
            return;
        }
        on_done(move(devices));
    }

private:
    ByteString m_root;
    ByteString m_folder;
};

NonnullOwnPtr<Transport> create_folder_transport(ByteString folder)
{
    return make<FolderTransport>(move(folder));
}

Optional<String> check_webdav_url(StringView text)
{
    auto url = URL::Parser::basic_parse(text);
    if (!url.has_value() || !url->host().has_value())
        return "Die WebDAV-Adresse ist ungültig."_string;
    if (url->scheme() == "https"sv)
        return {};
    // NB: Without TLS the account's password would travel in plain text. A server on this computer is the exception,
    //     as nothing leaves it.
    if (url->scheme() == "http"sv && url->host()->is_loopback_or_localhost())
        return {};
    return "Die WebDAV-Adresse muss mit https:// beginnen."_string;
}

namespace {

struct HttpResponse {
    u32 status { 0 };
    ByteBuffer body;
};

struct HttpState : RefCounted<HttpState> {
    AK_ALLOC_WITH_KMALLOC;

    HttpResponse response;
    bool too_large { false };
    Function<void(TransportResult<HttpResponse>)> on_complete;
};

}

// NB: A request lives until it finishes, which nothing else holds it for.
static HashTable<NonnullRefPtr<Requests::Request>>& requests_in_flight()
{
    static HashTable<NonnullRefPtr<Requests::Request>> requests;
    return requests;
}

static void http_request(ByteString const& method, URL::URL const& url, HTTP::HeaderList const& headers, ReadonlyBytes body, Function<void(TransportResult<HttpResponse>)> on_complete)
{
    auto client = Application::request_server_client();
    if (client.is_error()) {
        on_complete(error("Keine Netzwerkverbindung."sv));
        return;
    }
    auto request = client.value()->start_request(method, url, {}, headers, body, HTTP::CacheMode::NoStore, HTTP::Cookie::IncludeCredentials::No);
    if (!request) {
        on_complete(error("Der WebDAV-Server ist nicht erreichbar."sv));
        return;
    }
    requests_in_flight().set(*request);

    auto shared = adopt_ref(*new HttpState);
    shared->on_complete = move(on_complete);
    auto finish = [request = NonnullRefPtr { *request }, shared](Optional<TransportError> failure) {
        if (!shared->on_complete)
            return;
        auto callback = move(shared->on_complete);
        shared->on_complete = nullptr;
        requests_in_flight().remove(request);
        if (failure.has_value())
            callback(failure.release_value());
        else if (shared->too_large)
            callback(error("Eine Sync-Datei auf dem Server ist zu groß."sv));
        else
            callback(move(shared->response));
    };
    auto timeout = Core::Timer::create_single_shot(AK::Duration::from_seconds(60), [request = NonnullRefPtr { *request }] { request->stop(); });
    timeout->start();
    request->set_stop_callback([finish, timeout] {
        timeout->stop();
        finish(error("Der WebDAV-Server antwortet nicht."sv));
    });
    auto receive = [shared](ReadonlyBytes data) {
        if (shared->too_large)
            return;
        if (shared->response.body.size() + data.size() > MAXIMUM_FILE_SIZE || shared->response.body.try_append(data).is_error()) {
            shared->too_large = true;
            shared->response.body.clear();
        }
    };
    request->set_unbuffered_request_callbacks(
        [shared](NonnullRefPtr<HTTP::HeaderList>, Optional<u32> response_code, Optional<String> const&, Requests::CacheState) {
            shared->response.status = response_code.value_or(0);
        },
        [receive](Requests::ResponseData data) { receive(data.bytes()); },
        [receive](Core::ImmutableBytes data) { receive(data.bytes()); },
        [finish, timeout](u64, Requests::RequestTimingInfo const&, Optional<Requests::NetworkError> network_error) {
            timeout->stop();
            if (network_error.has_value())
                finish(error("Der WebDAV-Server ist nicht erreichbar."sv));
            else
                finish({});
        });
}

static Optional<TransportError> error_for_status(u32 status)
{
    if (status >= 200 && status < 300)
        return {};
    if (status == 401)
        return error("Der WebDAV-Server hat Benutzername oder Passwort abgelehnt."sv);
    if (status == 403)
        return error("Der WebDAV-Server verweigert den Zugriff."sv);
    if (status == 507)
        return error("Auf dem WebDAV-Server ist kein Platz mehr frei."sv);
    return TransportError { MUST(String::formatted("Der WebDAV-Server meldet den Fehler {}.", status)) };
}

// The hrefs of a WebDAV multistatus answer, each with its ETag. The answer is XML in the DAV: namespace under any prefix;
// only the elements needed here are looked at.
static Vector<std::pair<ByteString, ByteString>> parse_multistatus(StringView xml)
{
    Vector<std::pair<ByteString, ByteString>> entries;
    ByteString href;
    ByteString etag;
    bool in_response = false;
    StringView capturing;
    size_t position = 0;
    while (position < xml.length()) {
        auto open = xml.find('<', position);
        if (!open.has_value())
            break;
        auto close = xml.find('>', *open);
        if (!close.has_value())
            break;
        auto text = xml.substring_view(position, *open - position);
        if (!capturing.is_empty()) {
            if (capturing == "href"sv)
                href = ByteString::formatted("{}{}", href, text.trim_whitespace());
            else if (capturing == "getetag"sv)
                etag = ByteString::formatted("{}{}", etag, text.trim_whitespace());
        }
        auto tag = xml.substring_view(*open + 1, *close - *open - 1);
        position = *close + 1;
        if (tag.starts_with('?') || tag.starts_with('!'))
            continue;
        bool closing = tag.starts_with('/');
        if (closing)
            tag = tag.substring_view(1);
        bool self_closing = tag.ends_with('/');
        auto name = tag.substring_view(0, tag.find_any_of(" \t\r\n/"sv).value_or(tag.length()));
        if (auto colon = name.find(':'); colon.has_value())
            name = name.substring_view(*colon + 1);

        if (name.equals_ignoring_ascii_case("response"sv)) {
            if (closing) {
                if (in_response && !href.is_empty())
                    entries.append({ href, etag });
                in_response = false;
            } else if (!self_closing) {
                in_response = true;
                href = {};
                etag = {};
            }
            capturing = {};
            continue;
        }
        if (!in_response)
            continue;
        if (name.equals_ignoring_ascii_case("href"sv) || name.equals_ignoring_ascii_case("getetag"sv)) {
            if (closing || self_closing)
                capturing = {};
            else
                capturing = name.equals_ignoring_ascii_case("href"sv) ? "href"sv : "getetag"sv;
        }
    }
    return entries;
}

static ByteString decode_xml_entities(StringView text)
{
    return text.replace("&amp;"sv, "&"sv, ReplaceMode::All).replace("&quot;"sv, "\""sv, ReplaceMode::All).replace("&apos;"sv, "'"sv, ReplaceMode::All).replace("&lt;"sv, "<"sv, ReplaceMode::All).replace("&gt;"sv, ">"sv, ReplaceMode::All);
}

class WebDAVTransport final : public Transport {
public:
    AK_ALLOC_WITH_KMALLOC;

    explicit WebDAVTransport(WebDAVAccount account)
        : m_account(move(account))
    {
        auto base = m_account.url.serialize();
        if (!base.bytes_as_string_view().ends_with('/'))
            base = MUST(String::formatted("{}/", base));
        m_base = MUST(String::formatted("{}{}/", base, DIRECTORY_NAME));
        auto credentials = MUST(String::formatted("{}:{}", m_account.username, m_account.password));
        m_authorization = ByteString::formatted("Basic {}", MUST(encode_base64(credentials.bytes())));
    }

    virtual void prepare(Function<void(Optional<TransportError>)> on_done) override
    {
        if (auto problem = check_webdav_url(m_account.url.serialize()); problem.has_value()) {
            on_done(TransportError { *problem });
            return;
        }
        make_collection(m_base, [this, on_done = move(on_done)](Optional<TransportError> failure) mutable {
            if (failure.has_value()) {
                on_done(move(failure));
                return;
            }
            make_collection(MUST(String::formatted("{}{}/", m_base, DEVICES_DIRECTORY)), move(on_done));
        });
    }

    virtual void read(StringView name, Function<void(TransportResult<Optional<ByteBuffer>>)> on_done) override
    {
        if (!is_allowed_name(name)) {
            on_done(error("Ungültiger Dateiname."sv));
            return;
        }
        auto url = url_for(name);
        if (!url.has_value()) {
            on_done(error("Die WebDAV-Adresse ist ungültig."sv));
            return;
        }
        http_request("GET"sv, *url, headers(), {}, [on_done = move(on_done)](TransportResult<HttpResponse> result) {
            if (auto* failure = result.get_pointer<TransportError>()) {
                on_done(move(*failure));
                return;
            }
            auto& response = result.get<HttpResponse>();
            if (response.status == 404) {
                on_done(Optional<ByteBuffer> {});
                return;
            }
            if (auto failure = error_for_status(response.status); failure.has_value()) {
                on_done(failure.release_value());
                return;
            }
            on_done(Optional<ByteBuffer> { move(response.body) });
        });
    }

    virtual void write(StringView name, ByteBuffer contents, Function<void(Optional<TransportError>)> on_done) override
    {
        if (!is_allowed_name(name)) {
            on_done(error("Ungültiger Dateiname."sv));
            return;
        }
        auto url = url_for(name);
        if (!url.has_value()) {
            on_done(error("Die WebDAV-Adresse ist ungültig."sv));
            return;
        }
        auto request_headers = headers();
        request_headers->set({ "Content-Type"sv, "application/octet-stream"sv });
        http_request("PUT"sv, *url, request_headers, contents, [on_done = move(on_done)](TransportResult<HttpResponse> result) {
            if (auto* failure = result.get_pointer<TransportError>()) {
                on_done(move(*failure));
                return;
            }
            on_done(error_for_status(result.get<HttpResponse>().status));
        });
    }

    virtual void list_devices(Function<void(TransportResult<HashMap<String, String>>)> on_done) override
    {
        auto url = URL::Parser::basic_parse(MUST(String::formatted("{}{}/", m_base, DEVICES_DIRECTORY)));
        if (!url.has_value()) {
            on_done(error("Die WebDAV-Adresse ist ungültig."sv));
            return;
        }
        auto request_headers = headers();
        request_headers->set({ "Depth"sv, "1"sv });
        request_headers->set({ "Content-Type"sv, "application/xml; charset=utf-8"sv });
        static constexpr auto body = R"(<?xml version="1.0" encoding="utf-8"?><d:propfind xmlns:d="DAV:"><d:prop><d:getetag/><d:getcontentlength/><d:getlastmodified/></d:prop></d:propfind>)"sv;
        http_request("PROPFIND"sv, *url, request_headers, body.bytes(), [on_done = move(on_done)](TransportResult<HttpResponse> result) {
            if (auto* failure = result.get_pointer<TransportError>()) {
                on_done(move(*failure));
                return;
            }
            auto& response = result.get<HttpResponse>();
            if (response.status == 404) {
                on_done(HashMap<String, String> {});
                return;
            }
            if (auto failure = error_for_status(response.status); failure.has_value()) {
                on_done(failure.release_value());
                return;
            }
            HashMap<String, String> devices;
            for (auto const& [href, etag] : parse_multistatus(StringView { response.body.bytes() })) {
                auto path = URL::percent_decode(decode_xml_entities(href));
                auto name = LexicalPath::basename(path);
                auto id = device_id_of_file(name);
                if (!id.has_value())
                    continue;
                auto tag = String::from_byte_string(decode_xml_entities(etag));
                devices.set(*id, tag.is_error() ? String {} : tag.release_value());
            }
            on_done(move(devices));
        });
    }

private:
    NonnullRefPtr<HTTP::HeaderList> headers() const
    {
        auto list = HTTP::HeaderList::create();
        list->set({ "Authorization"sv, m_authorization });
        list->set({ "Accept"sv, "*/*"sv });
        return list;
    }

    Optional<URL::URL> url_for(StringView name) const
    {
        return URL::Parser::basic_parse(MUST(String::formatted("{}{}", m_base, name)));
    }

    void make_collection(String const& address, Function<void(Optional<TransportError>)> on_done)
    {
        auto url = URL::Parser::basic_parse(address);
        if (!url.has_value()) {
            on_done(error("Die WebDAV-Adresse ist ungültig."sv));
            return;
        }
        http_request("MKCOL"sv, *url, headers(), {}, [on_done = move(on_done)](TransportResult<HttpResponse> result) {
            if (auto* failure = result.get_pointer<TransportError>()) {
                on_done(move(*failure));
                return;
            }
            // NB: 405 means the collection is there already.
            auto status = result.get<HttpResponse>().status;
            if (status == 405 || status == 301 || status == 302)
                on_done({});
            else
                on_done(error_for_status(status));
        });
    }

    WebDAVAccount m_account;
    String m_base;
    ByteString m_authorization;
};

NonnullOwnPtr<Transport> create_webdav_transport(WebDAVAccount account)
{
    return make<WebDAVTransport>(move(account));
}

}
