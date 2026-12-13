/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibCore/File.h>
#include <LibCore/Timer.h>
#include <LibCrypto/Hash/Hash.h>
#include <LibRequests/Request.h>
#include <LibWebView/UpdateCheck.h>

#if defined(LADYBIRD_HAS_UPDATE_CHECK)

namespace WebView {

// A download of an update package that is under way. It tries the addresses of update_package_urls() one after another,
// each from the start, until one sends the whole package with the size and SHA-256 that the signed feed gives.
struct UpdateChecker::Download {
    AK_ALLOC_WITH_KMALLOC;

    UpdatePackage package;
    Vector<String> urls;
    size_t mirror { 0 };
    // The number of the current request, so that a callback of a request that was given up does nothing.
    u64 attempt { 0 };
    u8 redirects { 0 };
    Optional<URL::URL> redirect_to;

    ByteBuffer feed;
    ByteBuffer feed_signature;
    ByteString path;
    OwnPtr<Core::File> file;
    Optional<Crypto::Hash::Hasher> hasher;
    u64 received { 0 };
    RefPtr<Requests::Request> request;
    RefPtr<Core::Timer> stall_timer;
    Function<void(u64, u64)> on_progress;
    Function<void(ErrorOr<DownloadedUpdatePackage>)> on_done;
};

}

#endif
