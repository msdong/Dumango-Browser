/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibCore/System.h>
#include <LibWebView/ProfileSavingLock.h>

#if defined(AK_OS_WINDOWS)
#    include <AK/Windows.h>
#else
#    include <errno.h>
#    include <sys/file.h>
#endif

namespace WebView {

enum class LockResult {
    Locked,
    HeldByAnother,
    Failed,
};

static LockResult try_lock(Core::File& file)
{
#if defined(AK_OS_WINDOWS)
    OVERLAPPED overlapped {};
    if (LockFileEx(to_handle(file.fd()), LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, MAXDWORD, MAXDWORD, &overlapped))
        return LockResult::Locked;
    auto error = GetLastError();
    return error == ERROR_LOCK_VIOLATION || error == ERROR_IO_PENDING ? LockResult::HeldByAnother : LockResult::Failed;
#else
    while (flock(file.fd(), LOCK_EX | LOCK_NB) != 0) {
        if (errno == EINTR)
            continue;
        return errno == EWOULDBLOCK ? LockResult::HeldByAnother : LockResult::Failed;
    }
    return LockResult::Locked;
#endif
}

static ErrorOr<NonnullOwnPtr<Core::File>> open_lock_file(ByteString const& data_directory)
{
    return Core::File::open(ByteString::formatted("{}/saving.lock", data_directory), Core::File::OpenMode::ReadWrite, 0600);
}

ProfileSavingLock::ProfileSavingLock(NonnullOwnPtr<Core::File> file)
    : m_file(move(file))
{
}

OwnPtr<ProfileSavingLock> ProfileSavingLock::try_acquire(ByteString const& data_directory)
{
    auto file = open_lock_file(data_directory);
    if (file.is_error() || try_lock(*file.value()) != LockResult::Locked)
        return {};
    return adopt_own(*new ProfileSavingLock(file.release_value()));
}

bool ProfileSavingLock::wait_until_saved(ByteString const& data_directory, AK::Duration timeout)
{
    auto file = open_lock_file(data_directory);
    // NB: Without a lock file, as in a profile that is just being made, there is nothing to wait for.
    if (file.is_error())
        return true;

    auto deadline = MonotonicTime::now() + timeout;
    while (try_lock(*file.value()) == LockResult::HeldByAnother) {
        if (MonotonicTime::now() >= deadline)
            return false;
        (void)Core::System::sleep_ms(10);
    }
    return true;
}

}
