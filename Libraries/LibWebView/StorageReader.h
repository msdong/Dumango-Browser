/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ConditionVariable.h>
#include <AK/Function.h>
#include <AK/HashMap.h>
#include <AK/LexicalPath.h>
#include <AK/Mutex.h>
#include <AK/Optional.h>
#include <AK/Queue.h>
#include <AK/String.h>
#include <AK/Utf16String.h>
#include <AK/Vector.h>
#include <LibCore/Forward.h>
#include <LibDatabase/Forward.h>
#include <LibThreading/Forward.h>
#include <LibWebCommon/StorageAPI/StorageEndpoint.h>
#include <LibWebView/Export.h>

namespace WebView {

// Reads large items of web storage on a thread of its own, over its own connection to the profile's database, as every
// input passes through the browser's main thread and would wait there for the disk.
class WEBVIEW_API StorageReader {
public:
    AK_ALLOC_WITH_KMALLOC;

    using Values = Vector<Optional<Utf16String>>;

    // Runs on the reading thread with the values, or with nothing if they could not be read, and returns what to run on
    // the thread that asked.
    using Prepare = Function<Function<void()>(Optional<Values>)>;

    explicit StorageReader(LexicalPath database_path);
    ~StorageReader();

    // Values the database does not have yet, or nothing for items that it still has but should not.
    using Unwritten = HashMap<Utf16String, Optional<Utf16String>>;

    // Everything written before the call is read, given that the caller names what is still being written.
    void read(Web::StorageAPI::StorageEndpointType, String const& storage_key, Vector<Utf16String> keys, Unwritten, Prepare);

    // The values of the first of the keys, as many as one answer has room for but at least one, and nothing for a key
    // that is not there.
    static Values read_what_fits(ReadonlySpan<Utf16String> keys, Function<Optional<Utf16String>(Utf16String const&)> const& read_item);

private:
    struct Job {
        Web::StorageAPI::StorageEndpointType storage_endpoint;
        String storage_key;
        Vector<Utf16String> keys;
        Unwritten unwritten;
        Prepare prepare;
        NonnullRefPtr<Core::WeakEventLoopReference> event_loop;
    };

    intptr_t thread_main();

    LexicalPath m_database_path;
    Mutex m_mutex;
    ConditionVariable m_condition { m_mutex };
    Queue<Job> m_jobs;
    bool m_stopping { false };
    NonnullRefPtr<Threading::Thread> m_thread;
};

}
