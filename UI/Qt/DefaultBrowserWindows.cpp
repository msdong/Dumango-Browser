/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <UI/Qt/DefaultBrowserWindows.h>

#include <AK/Windows.h>
#include <objbase.h>
#include <shellapi.h>
#include <shobjidl.h>

namespace Ladybird {

using WebView::DefaultBrowserStatus;

// What the installer registers; Meta/CMake/windows/dumango-installer.nsi has the same names.
static constexpr wchar_t const* capabilities_key = L"Software\\Clients\\StartMenuInternet\\DumangoBrowser\\Capabilities";
static constexpr wchar_t const* registered_application_name = L"Dumango Browser";
static constexpr wchar_t const* prog_id = L"DumangoHTML";

static bool is_registered()
{
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, capabilities_key, 0, KEY_READ, &key) != ERROR_SUCCESS)
        return false;
    RegCloseKey(key);
    return RegGetValueW(HKEY_LOCAL_MACHINE, L"Software\\RegisteredApplications", registered_application_name, RRF_RT_REG_SZ, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
}

static DefaultBrowserStatus read_status()
{
    // A browser that the installer did not install, such as a development build, cannot be picked in the settings.
    if (!is_registered())
        return DefaultBrowserStatus::Unavailable;

    // The main thread of the browser already uses COM through Qt; a thread that does not yet is set up here.
    HRESULT initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    bool uninitialize = SUCCEEDED(initialized);

    IApplicationAssociationRegistration* registration = nullptr;
    auto status = DefaultBrowserStatus::Unavailable;
    if (SUCCEEDED(CoCreateInstance(CLSID_ApplicationAssociationRegistration, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&registration)))) {
        status = DefaultBrowserStatus::Default;
        for (auto const* scheme : { L"http", L"https" }) {
            LPWSTR current = nullptr;
            if (FAILED(registration->QueryCurrentDefault(scheme, AT_URLPROTOCOL, AL_EFFECTIVE, &current))) {
                status = DefaultBrowserStatus::NotDefault;
                continue;
            }
            if (_wcsicmp(current, prog_id) != 0)
                status = DefaultBrowserStatus::NotDefault;
            CoTaskMemFree(current);
        }
        registration->Release();
    }

    if (uninitialize)
        CoUninitialize();
    return status;
}

void DefaultBrowserWindows::refresh()
{
    did_read_status(read_status());
}

void DefaultBrowserWindows::make_default(Function<void(WebView::MakeDefaultBrowserResult const&)> on_complete)
{
    // The settings open on the browser's own page, where the user picks it for web links and pages. Whether they did is
    // read once they come back.
    auto result = reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", L"ms-settings:defaultapps?registeredAppMachine=Dumango%20Browser", nullptr, nullptr, SW_SHOWNORMAL));
    if (result <= 32) {
        on_complete({ .failed = true, .system_message = "Die Windows-Einstellungen ließen sich nicht öffnen."_string });
        return;
    }
    on_complete({});
}

}
