/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/ByteBuffer.h>
#include <AK/Format.h>
#include <AK/ScopeGuard.h>
#include <Services/RendererSandbox.h>

#include <AK/Windows.h>

namespace RendererSandbox {

// The browser starts a renderer with a restricted token at low integrity, inside a job, with exploit mitigations on
// (see Core::Process::spawn). The restricted token reads only what every user of the machine may read. Here the renderer checks that it is confined before it handles any content, confines
// itself where it was not, and turns on what can only be turned on from inside.

static ErrorOr<DWORD> integrity_level(HANDLE token)
{
    DWORD size = 0;
    GetTokenInformation(token, TokenIntegrityLevel, nullptr, 0, &size);
    if (size == 0)
        return Error::from_windows_error();
    auto buffer = TRY(ByteBuffer::create_zeroed(size));
    if (!GetTokenInformation(token, TokenIntegrityLevel, buffer.data(), size, &size))
        return Error::from_windows_error();
    auto const& label = *reinterpret_cast<TOKEN_MANDATORY_LABEL const*>(buffer.data());
    auto sub_authority_count = *GetSidSubAuthorityCount(label.Label.Sid);
    if (sub_authority_count == 0)
        return Error::from_string_literal("The integrity label has no level");
    return *GetSidSubAuthority(label.Label.Sid, sub_authority_count - 1);
}

static ErrorOr<void> lower_integrity_to_low(HANDLE token)
{
    BYTE sid[SECURITY_MAX_SID_SIZE] {};
    DWORD sid_size = sizeof(sid);
    if (!CreateWellKnownSid(WinLowLabelSid, nullptr, sid, &sid_size))
        return Error::from_windows_error();
    TOKEN_MANDATORY_LABEL label {};
    label.Label.Sid = sid;
    label.Label.Attributes = SE_GROUP_INTEGRITY;
    if (!SetTokenInformation(token, TokenIntegrityLevel, &label, sizeof(label) + sid_size))
        return Error::from_windows_error();
    return {};
}

// Removes every privilege but the one to traverse folders, which opening a file by its path needs. A removed privilege
// cannot be enabled again.
static ErrorOr<void> remove_privileges(HANDLE token)
{
    DWORD size = 0;
    GetTokenInformation(token, TokenPrivileges, nullptr, 0, &size);
    if (size == 0)
        return Error::from_windows_error();
    auto buffer = TRY(ByteBuffer::create_zeroed(size));
    if (!GetTokenInformation(token, TokenPrivileges, buffer.data(), size, &size))
        return Error::from_windows_error();
    auto& privileges = *reinterpret_cast<TOKEN_PRIVILEGES*>(buffer.data());

    LUID change_notify {};
    if (!LookupPrivilegeValueW(nullptr, L"SeChangeNotifyPrivilege", &change_notify))
        return Error::from_windows_error();

    // Only the privileges to remove stay in the list, so the one to traverse folders is left as it is.
    DWORD removed = 0;
    for (DWORD i = 0; i < privileges.PrivilegeCount; ++i) {
        auto privilege = privileges.Privileges[i];
        if (privilege.Luid.LowPart == change_notify.LowPart && privilege.Luid.HighPart == change_notify.HighPart)
            continue;
        privilege.Attributes = SE_PRIVILEGE_REMOVED;
        privileges.Privileges[removed++] = privilege;
    }
    if (removed == 0)
        return {};
    privileges.PrivilegeCount = removed;

    if (!AdjustTokenPrivileges(token, FALSE, &privileges, 0, nullptr, nullptr))
        return Error::from_windows_error();
    if (GetLastError() == ERROR_NOT_ALL_ASSIGNED)
        return Error::from_string_literal("Not every privilege could be removed");
    return {};
}

template<typename Policy>
static void set_mitigation(PROCESS_MITIGATION_POLICY kind, Policy policy, StringView name)
{
    if (!SetProcessMitigationPolicy(kind, &policy, sizeof(policy)))
        dbgln("RendererSandbox: Could not turn on the {} mitigation: {}", name, Error::from_windows_error());
}

ErrorOr<void> apply_sandbox(StringView)
{
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY | TOKEN_ADJUST_DEFAULT | TOKEN_ADJUST_PRIVILEGES, &token))
        return Error::from_windows_error();
    ScopeGuard close_token = [&] { CloseHandle(token); };

    TRY(remove_privileges(token));

    // Low integrity is what keeps a compromised renderer from the user's files, the registry and the browser itself,
    // so a renderer that cannot have it does not run.
    if (TRY(integrity_level(token)) > SECURITY_MANDATORY_LOW_RID) {
        dbgln("RendererSandbox: The renderer was started above low integrity, lowering it now");
        TRY(lower_integrity_to_low(token));
        if (TRY(integrity_level(token)) > SECURITY_MANDATORY_LOW_RID)
            return Error::from_string_literal("The renderer could not lower its integrity level");
    }

    // NB: A restricted token keeps the renderer from reading the user's files. The browser starts it without one only
    //     where its program cannot be read with one, and says so then.
    if (!IsTokenRestricted(token))
        dbgln("RendererSandbox: The renderer runs without a restricted token, so it can read the files of the user");

    BOOL is_in_job = FALSE;
    if (IsProcessInJob(GetCurrentProcess(), nullptr, &is_in_job) && !is_in_job)
        dbgln("RendererSandbox: The renderer is not in a job, so it could start processes of its own");

    // These repeat what the browser asked for at start-up, for a renderer that was started some other way.
    PROCESS_MITIGATION_EXTENSION_POINT_DISABLE_POLICY extension_points {};
    extension_points.DisableExtensionPoints = 1;
    set_mitigation(ProcessExtensionPointDisablePolicy, extension_points, "extension point"sv);

    PROCESS_MITIGATION_IMAGE_LOAD_POLICY image_load {};
    image_load.NoLowMandatoryLabelImages = 1;
    set_mitigation(ProcessImageLoadPolicy, image_load, "image load"sv);

    return {};
}

// The banking window's renderers run only with the restricted token, which keeps them from reading the user's files, at
// low integrity and in the job, which keeps them from starting processes and from the clipboard and other windows.
ErrorOr<void> verify_strict_confinement()
{
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
        return Error::from_windows_error();
    ScopeGuard close_token = [&] { CloseHandle(token); };

    if (TRY(integrity_level(token)) > SECURITY_MANDATORY_LOW_RID)
        return Error::from_string_literal("The renderer does not run at low integrity");
    if (!IsTokenRestricted(token))
        return Error::from_string_literal("The renderer runs without a restricted token");
    BOOL is_in_job = FALSE;
    if (!IsProcessInJob(GetCurrentProcess(), nullptr, &is_in_job))
        return Error::from_windows_error();
    if (!is_in_job)
        return Error::from_string_literal("The renderer is not in a job");
    return {};
}

}
