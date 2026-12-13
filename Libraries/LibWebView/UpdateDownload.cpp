/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Hex.h>
#include <AK/LexicalPath.h>
#include <AK/StringBuilder.h>
#include <LibCore/DirIterator.h>
#include <LibCore/EventLoop.h>
#include <LibCore/System.h>
#include <LibHTTP/HeaderList.h>
#include <LibRequests/NetworkError.h>
#include <LibRequests/RequestClient.h>
#include <LibURL/Parser.h>
#include <LibWebCommon/Loader/UserAgent.h>
#include <LibWebView/Application.h>
#include <LibWebView/UpdateDownload.h>

namespace WebView {

#if defined(LADYBIRD_HAS_UPDATE_CHECK)

// A server that sends nothing for this long counts as gone, and the next address takes over. A package of tens of
// megabytes arrives in steady pieces, so a stall of this length is no slow line but a dead one.
static constexpr auto download_stall_timeout = AK::Duration::from_seconds(30);

// GitHub answers a release download with a redirect to the host that stores the file.
static constexpr u8 maximum_redirects = 5;

// Numbers every request of every download, so that a callback of a request that was given up never mistakes a later one
// for its own.
static u64 s_download_attempts = 0;

// A timer or a request may be what is calling right now, so it is let go of only once that call has returned.
struct DownloadParts {
    RefPtr<Core::Timer> timer;
    RefPtr<Requests::Request> request;
};
static void let_go_later(DownloadParts parts)
{
    if (parts.timer)
        parts.timer->stop();
    if (parts.request)
        parts.request->stop();
    Core::deferred_invoke([parts = move(parts)] { });
}

// NB: GitHub stores an uploaded asset under its name with every character other than ASCII letters, digits, '.', '-'
//     and '_' replaced by '.', so the "~" of a Debian package name becomes "." there.
static String github_asset_name(StringView file_name)
{
    StringBuilder builder;
    for (auto byte : file_name.bytes())
        builder.append(is_ascii_alphanumeric(byte) || byte == '.' || byte == '-' || byte == '_' ? static_cast<char>(byte) : '.');
    return builder.to_string_without_validation();
}

Vector<String> update_package_urls(UpdatePackage const& package)
{
    return {
        package.url,
        MUST(String::formatted(DUMANGO_GITHUB_REPOSITORY_URL "/releases/download/{}/{}", package.version, github_asset_name(package.file_name))),
        MUST(String::formatted(DUMANGO_LEGACY_REPOSITORY_URL "/releases/download/{}/{}", package.version, package.file_name)),
    };
}

// NB: The package goes into a directory that only the user can read and write, under a name of the browser's own, and
//     counts only once its size and SHA-256 match what the signed feed says.
void UpdateChecker::download_update(String const& version, Function<void(u64, u64)> on_progress, Function<void(ErrorOr<DownloadedUpdatePackage>)> on_done)
{
    if (m_download) {
        on_done(Error::from_string_literal("An update is already being downloaded"));
        return;
    }
    if (!m_package.has_value() || m_package->version != version) {
        on_done(Error::from_string_literal("The update is not known from a signed release list"));
        return;
    }

    auto directory = LexicalPath::join(LexicalPath { m_state_path }.dirname(), "Updates"sv).string();
    if (auto result = Core::System::mkdir(directory, 0700); result.is_error() && result.error().code() != EEXIST) {
        on_done(result.release_error());
        return;
    }
    if (auto result = Core::System::chmod(directory, 0700); result.is_error()) {
        on_done(result.release_error());
        return;
    }
    // Packages of earlier updates are of no further use.
    Core::DirIterator iterator { directory, Core::DirIterator::SkipParentAndBaseDir };
    while (iterator.has_next()) {
        auto name = iterator.next_path();
        if (name.ends_with(".rpm"sv) || name.ends_with(".deb"sv) || name.ends_with(".exe"sv) || name.ends_with(".part"sv) || name.ends_with(".releases.json"sv) || name.ends_with(".releases.json.sig"sv))
            (void)Core::System::unlink(LexicalPath::join(directory, name).string());
    }

    auto download = make<Download>();
    download->package = *m_package;
    download->urls = update_package_urls(*m_package);
    download->feed = MUST(ByteBuffer::copy(m_verified_feed));
    download->feed_signature = MUST(ByteBuffer::copy(m_verified_feed_signature));
    download->path = LexicalPath::join(directory, ByteString::formatted("{}.part", m_package->file_name)).string();
    download->on_progress = move(on_progress);
    download->on_done = move(on_done);
    m_download = move(download);
    start_download_attempt({});
}

void UpdateChecker::restart_stall_timer()
{
    auto& download = *m_download;
    if (!download.stall_timer) {
        download.stall_timer = Core::Timer::create_single_shot(download_stall_timeout, [weak_this = make_weak_ptr()] {
            if (weak_this && weak_this->m_download)
                weak_this->try_next_mirror(Error::from_string_literal("The server stopped sending the update"));
        });
    }
    download.stall_timer->restart();
}

// Starts the download from the current address, or from where it redirected to, and always from the first byte: what an
// earlier address sent is thrown away, so that no package is ever pieced together from two servers.
void UpdateChecker::start_download_attempt(Optional<URL::URL> redirected)
{
    auto& download = *m_download;
    auto attempt = download.attempt = ++s_download_attempts;
    download.redirect_to = {};
    download.received = 0;
    download.hasher.clear();
    download.hasher.emplace(Crypto::Hash::HashKind::SHA256);
    download.file = nullptr;
    auto file = Core::File::open(download.path, Core::File::OpenMode::Write | Core::File::OpenMode::Truncate | Core::File::OpenMode::NoFollow, 0600);
    if (file.is_error()) {
        finish_download(file.release_error());
        return;
    }
    download.file = file.release_value();
    if (download.on_progress)
        download.on_progress(0, download.package.size);

    auto client = Application::request_server_client(IsPrivate::No);
    auto url = redirected.has_value() ? move(redirected) : URL::Parser::basic_parse(download.urls[download.mirror]);
    if (client.is_error() || !url.has_value()) {
        try_next_mirror(Error::from_string_literal("Unable to start the download of the update"));
        return;
    }
    auto headers = HTTP::HeaderList::create();
    headers->set({ "User-Agent"sv, Web::default_user_agent });
    download.request = client.value()->start_request("GET"sv, *url, {}, *headers, {}, HTTP::CacheMode::NoStore, HTTP::Cookie::IncludeCredentials::No);
    if (!download.request) {
        try_next_mirror(Error::from_string_literal("Unable to start the download of the update"));
        return;
    }
    restart_stall_timer();

    // The download this callback belongs to, if it is still the current one.
    auto current = [attempt](UpdateChecker* self) -> Download* {
        if (!self || !self->m_download || self->m_download->attempt != attempt)
            return nullptr;
        return self->m_download.ptr();
    };

    auto receive = [weak_this = make_weak_ptr(), current](ReadonlyBytes data) {
        auto* download = current(weak_this.ptr());
        if (!download || download->redirect_to.has_value())
            return;
        weak_this->restart_stall_timer();
        if (data.size() > download->package.size - download->received) {
            weak_this->try_next_mirror(Error::from_string_literal("The update is larger than the release list says"));
            return;
        }
        if (auto result = download->file->write_until_depleted(data); result.is_error()) {
            weak_this->finish_download(result.release_error());
            return;
        }
        download->hasher->update(data);
        download->received += data.size();
        if (download->on_progress)
            download->on_progress(download->received, download->package.size);
    };
    download.request->set_unbuffered_request_callbacks(
        [weak_this = make_weak_ptr(), current, url = *url](NonnullRefPtr<HTTP::HeaderList> response_headers, Optional<u32> response_code, Optional<String> const&, Requests::CacheState) {
            auto* download = current(weak_this.ptr());
            if (!download || response_code == 200u)
                return;
            if (response_code.has_value() && first_is_one_of(*response_code, 301u, 302u, 303u, 307u, 308u) && download->redirects < maximum_redirects) {
                auto location = response_headers->get("Location"sv);
                auto target = location.has_value() ? URL::Parser::basic_parse(*location, url) : Optional<URL::URL> {};
                // NB: Whatever host the file comes from, only the SHA-256 of the signed feed makes it count; and yet it
                //     travels over HTTPS only.
                if (target.has_value() && target->scheme() == "https"sv) {
                    ++download->redirects;
                    download->redirect_to = target.release_value();
                    return;
                }
            }
            weak_this->try_next_mirror(Error::from_string_literal("The server did not send the update"));
        },
        [receive](Requests::ResponseData data) { receive(data.bytes()); },
        [receive](Core::ImmutableBytes data) { receive(data.bytes()); },
        [weak_this = make_weak_ptr(), current](u64, Requests::RequestTimingInfo const&, Optional<Requests::NetworkError> network_error) {
            auto* download = current(weak_this.ptr());
            if (!download)
                return;
            if (network_error.has_value()) {
                warnln("Unable to download the update: {}", Requests::network_error_to_string(*network_error));
                weak_this->try_next_mirror(Error::from_string_literal("The download of the update failed"));
                return;
            }
            if (auto target = move(download->redirect_to); target.has_value()) {
                // A request cannot be destroyed from inside its own callback.
                Core::deferred_invoke([request = move(download->request)] { });
                weak_this->start_download_attempt(move(target));
                return;
            }
            weak_this->finish_download({});
        });
}

// Gives up the current address, and goes on with the next one; once every address has failed, the download fails.
void UpdateChecker::try_next_mirror(Error error)
{
    auto& download = *m_download;
    warnln("Unable to download the update from {}: {}", download.urls[download.mirror], error);
    if (download.stall_timer)
        download.stall_timer->stop();
    if (auto request = move(download.request)) {
        request->stop();
        // A request cannot be destroyed from inside its own callback.
        Core::deferred_invoke([request = move(request)] { });
    }
    download.attempt = ++s_download_attempts;
    if (++download.mirror >= download.urls.size()) {
        finish_download(move(error));
        return;
    }
    download.redirects = 0;
    // NB: Starting over from inside a callback of the request just given up would run into that request's teardown.
    Core::deferred_invoke([weak_this = make_weak_ptr(), attempt = download.attempt] {
        if (weak_this && weak_this->m_download && weak_this->m_download->attempt == attempt)
            weak_this->start_download_attempt({});
    });
}

void UpdateChecker::cancel_download()
{
    if (!m_download)
        return;
    auto download = move(m_download);
    let_go_later({ move(download->stall_timer), move(download->request) });
    download->file = nullptr;
    (void)Core::System::unlink(download->path);
}

void UpdateChecker::finish_download(ErrorOr<void> result)
{
    if (!m_download)
        return;
    // A package that arrived whole but not as the signed feed describes it may be a damaged copy on one server; the
    // next address gets its chance.
    if (!result.is_error() && m_download->mirror + 1 < m_download->urls.size()) {
        if (m_download->received != m_download->package.size)
            return try_next_mirror(Error::from_string_literal("The update does not have the size that the release list says"));
    }

    auto download = move(m_download);
    let_go_later({ move(download->stall_timer), move(download->request) });
    download->file = nullptr;

    auto fail = [&](Error error) {
        (void)Core::System::unlink(download->path);
        download->on_done(move(error));
    };
    if (result.is_error())
        return fail(result.release_error());
    if (download->received != download->package.size)
        return fail(Error::from_string_literal("The update does not have the size that the release list says"));
    auto digest = download->hasher->finish();
    if (digest.bytes() != download->package.sha256.bytes()) {
        if (download->mirror + 1 < download->urls.size()) {
            m_download = move(download);
            return try_next_mirror(Error::from_string_literal("The update does not have the SHA-256 that the release list says"));
        }
        return fail(Error::from_string_literal("The update does not have the SHA-256 that the release list says"));
    }

    auto path = LexicalPath::join(LexicalPath { download->path }.dirname(), download->package.file_name).string();

    // The helper that installs the package as root checks the feed's signature itself, so that only a package of a
    // signed release reaches root, whoever starts the helper. The feed and its signature lie beside the package.
    auto write_beside_package = [&](StringView suffix, ReadonlyBytes contents) -> ErrorOr<void> {
        auto file = TRY(Core::File::open(ByteString::formatted("{}{}", path, suffix), Core::File::OpenMode::Write | Core::File::OpenMode::Truncate | Core::File::OpenMode::NoFollow, 0600));
        TRY(file->write_until_depleted(contents));
        return {};
    };
    if (download->feed.is_empty() || download->feed_signature.is_empty())
        return fail(Error::from_string_literal("The signed release list of the update is missing"));
    if (auto written = write_beside_package(".releases.json"sv, download->feed); written.is_error())
        return fail(written.release_error());
    if (auto written = write_beside_package(".releases.json.sig"sv, download->feed_signature); written.is_error())
        return fail(written.release_error());

    if (auto renamed = Core::System::rename(download->path, path); renamed.is_error())
        return fail(renamed.release_error());
    download->on_done(DownloadedUpdatePackage { move(path), encode_hex(download->package.sha256.bytes()) });
}

#endif

}
