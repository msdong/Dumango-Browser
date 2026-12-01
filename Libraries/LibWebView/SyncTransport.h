/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/ByteString.h>
#include <AK/Function.h>
#include <AK/HashMap.h>
#include <AK/NonnullOwnPtr.h>
#include <AK/Optional.h>
#include <AK/String.h>
#include <AK/kmalloc.h>
#include <LibURL/URL.h>
#include <LibWebView/Forward.h>

namespace WebView::Sync {

// Why a sync could not reach its place, in words for the user.
struct TransportError {
    String message;
};

template<typename T>
using TransportResult = Variant<T, TransportError>;

// The place where the devices of a sync keep their files: sync.json, and one file per device in devices/.
class WEBVIEW_API Transport {
public:
    virtual ~Transport() = default;

    // Makes the directories the files go into, unless they are there.
    virtual void prepare(Function<void(Optional<TransportError>)>) = 0;
    // Reads a file. Gives nothing if there is no such file.
    virtual void read(StringView name, Function<void(TransportResult<Optional<ByteBuffer>>)>) = 0;
    virtual void write(StringView name, ByteBuffer, Function<void(Optional<TransportError>)>) = 0;
    // The device files there are, each with a tag that changes whenever the file does.
    virtual void list_devices(Function<void(TransportResult<HashMap<String, String>>)>) = 0;
};

// A folder, which may be one that another program keeps in sync, such as Syncthing, Nextcloud or a network drive.
WEBVIEW_API NonnullOwnPtr<Transport> create_folder_transport(ByteString folder);

// A WebDAV server, such as Nextcloud, ownCloud or a NAS. Only HTTPS is allowed, but for a server on this computer.
struct WebDAVAccount {
    URL::URL url;
    String username;
    String password;
};
WEBVIEW_API NonnullOwnPtr<Transport> create_webdav_transport(WebDAVAccount);
WEBVIEW_API Optional<String> check_webdav_url(StringView url);

// The name of the directory a sync's files go into, in the folder or under the WebDAV address.
constexpr auto DIRECTORY_NAME = "DumangoSync"sv;

}
