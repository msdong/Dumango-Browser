/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Atomic.h>
#include <AK/ByteBuffer.h>
#include <LibWeb/HTML/Scripting/Environments.h>
#include <LibWeb/HTML/Window.h>
#include <LibWeb/ServiceWorker/CacheStorageClient.h>
#include <LibWeb/StorageAPI/FileSystemClient.h>

namespace Web::StorageAPI {

static Atomic<bool> s_process_has_used_file_system_locks { false };

bool process_has_used_file_system_locks()
{
    return s_process_has_used_file_system_locks.load();
}

// The operations of FileSystemStore that take a lock on a file: OpenWritable and OpenAccessHandle.
static bool takes_file_lock(u8 operation)
{
    return operation == 7 || operation == 11;
}

extern "C" {

// Declared on the Rust side in Bindings/Rust/src/file_system/client.rs.
bool web_file_system_request(HTML::EnvironmentSettingsObject*, u8 const* request, size_t request_size, void* response, void (*append_response)(void*, u8 const*, size_t));
}

// Hands a request of the origin private file system to the browser process, over the connection of this thread: the
// window's process or the worker's thread. The browser process obtains the storage key itself.
bool web_file_system_request(HTML::EnvironmentSettingsObject* environment, u8 const* request, size_t request_size, void* response, void (*append_response)(void*, u8 const*, size_t))
{
    auto* client = ServiceWorker::cache_storage_client_for_this_thread();
    if (!client || !environment)
        return false;
    auto request_buffer = ByteBuffer::copy(ReadonlyBytes { request, request_size });
    if (request_buffer.is_error())
        return false;
    auto response_buffer = client->file_system_request(*environment, request_buffer.value());
    if (!response_buffer.has_value())
        return false;
    // NB: Status 0 is Ok.
    if (request_size > 0 && takes_file_lock(request[0]) && !response_buffer->is_empty() && response_buffer->data()[0] == 0) {
        s_process_has_used_file_system_locks.store(true);
        if (auto* window = HTML::window_from_global_object(environment->global_object()))
            window->did_use_file_system_locks();
    }
    append_response(response, response_buffer->data(), response_buffer->size());
    return true;
}

}
