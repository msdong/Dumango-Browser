/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteString.h>
#include <AK/NonnullOwnPtr.h>
#include <AK/OwnPtr.h>
#include <AK/Time.h>
#include <LibCore/File.h>
#include <LibWebView/Forward.h>

namespace WebView {

// Held by a browser that ends for as long as it still saves changes of its profile, which takes a while on a busy disk.
// Its windows are gone by then and the profile is free for the next launch. That launch waits here before it reads the
// profile, as it would otherwise start with old values, and see them written over its own later.
// The system releases the lock with the process that holds it, however that ends.
class WEBVIEW_API ProfileSavingLock {
    AK_MAKE_NONCOPYABLE(ProfileSavingLock);
    AK_MAKE_NONMOVABLE(ProfileSavingLock);
    AK_ALLOC_WITH_KMALLOC;

public:
    // Returns null if another process holds the lock, or if there can be none.
    static OwnPtr<ProfileSavingLock> try_acquire(ByteString const& data_directory);

    // Returns whether everything was saved in time.
    static bool wait_until_saved(ByteString const& data_directory, AK::Duration timeout);

    ~ProfileSavingLock() = default;

private:
    explicit ProfileSavingLock(NonnullOwnPtr<Core::File>);

    NonnullOwnPtr<Core::File> m_file;
};

}
