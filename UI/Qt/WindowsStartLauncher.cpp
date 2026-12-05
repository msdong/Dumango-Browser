/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Starts Dumango Browser on Windows from the start menu and the desktop, and shows at once that it is starting.
//
// The browser loads more than a hundred libraries before it can show a window. Windows Defender checks each library
// that is not signed before letting it load, and asks its cloud about each of them on the first launch after the
// computer starts, which can take more than a minute. Meanwhile Windows only shows a busy cursor for a few seconds,
// so users click again and again. This program only uses libraries of Windows itself, so it starts at once. It starts
// the browser with its own arguments, and shows a small window until the browser shows its own, or ends because the
// browser that was already running took over. Clicking again while that window is shown only brings it to the front.

#ifndef NOMINMAX
#    define NOMINMAX
#endif
#include <windows.h>

#include <shellapi.h>

static constexpr wchar_t window_class_name[] = L"DumangoBrowserStartWindow";
static constexpr wchar_t mutex_name[] = L"Local\\DumangoBrowserStartWindow";
static constexpr UINT_PTR poll_timer = 1;
static constexpr UINT poll_interval_ms = 200;
// A browser that hands over to the one already running, or shows its window right away, needs no window from us.
static constexpr DWORD quiet_time_ms = 1500;
// The window goes away after this long in any case, so it never stays behind.
static constexpr DWORD longest_time_ms = 4 * 60 * 1000;

static HANDLE s_browser_process;
static DWORD s_browser_process_id;
static DWORD s_started_at;
static HWND s_window;
static HFONT s_title_font;
static HFONT s_text_font;
static unsigned s_animation_step;

struct WindowSearch {
    DWORD process_id;
    bool found;
};

static BOOL CALLBACK find_visible_window_of_process(HWND window, LPARAM parameter)
{
    auto& search = *reinterpret_cast<WindowSearch*>(parameter);
    DWORD process_id = 0;
    GetWindowThreadProcessId(window, &process_id);
    if (process_id != search.process_id || !IsWindowVisible(window) || GetWindow(window, GW_OWNER) != nullptr)
        return TRUE;
    RECT rect {};
    if (!GetWindowRect(window, &rect) || rect.right - rect.left < 200 || rect.bottom - rect.top < 150)
        return TRUE;
    search.found = true;
    return FALSE;
}

// Whether there is nothing more to wait for: the browser shows a window, or it ended.
static bool browser_is_there_or_gone()
{
    if (WaitForSingleObject(s_browser_process, 0) == WAIT_OBJECT_0)
        return true;
    WindowSearch search { s_browser_process_id, false };
    EnumWindows(find_visible_window_of_process, reinterpret_cast<LPARAM>(&search));
    return search.found;
}

static int scaled(HWND window, int value)
{
    return MulDiv(value, static_cast<int>(GetDpiForWindow(window)), 96);
}

static void create_fonts(HWND window)
{
    if (s_title_font)
        DeleteObject(s_title_font);
    if (s_text_font)
        DeleteObject(s_text_font);
    s_title_font = CreateFontW(-scaled(window, 17), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
        CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    s_text_font = CreateFontW(-scaled(window, 13), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
        CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
}

static bool uses_dark_theme()
{
    DWORD value = 1;
    DWORD size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme",
            RRF_RT_REG_DWORD, nullptr, &value, &size)
        != ERROR_SUCCESS)
        return false;
    return value == 0;
}

static void paint(HWND window)
{
    PAINTSTRUCT paint_struct;
    auto dc = BeginPaint(window, &paint_struct);
    RECT client {};
    GetClientRect(window, &client);

    auto dark = uses_dark_theme();
    auto background = dark ? RGB(32, 32, 36) : RGB(255, 255, 255);
    auto foreground = dark ? RGB(240, 240, 245) : RGB(28, 28, 32);
    auto secondary = dark ? RGB(170, 170, 180) : RGB(95, 95, 105);
    auto accent = RGB(124, 77, 255);
    auto track = dark ? RGB(60, 60, 68) : RGB(228, 228, 236);

    auto background_brush = CreateSolidBrush(background);
    FillRect(dc, &client, background_brush);
    DeleteObject(background_brush);

    SetBkMode(dc, TRANSPARENT);
    auto margin = scaled(window, 24);

    auto icon = reinterpret_cast<HICON>(GetClassLongPtrW(window, GCLP_HICON));
    auto icon_size = scaled(window, 32);
    if (icon)
        DrawIconEx(dc, margin, margin, icon, icon_size, icon_size, 0, nullptr, DI_NORMAL);

    RECT title_rect { margin + icon_size + scaled(window, 14), margin - scaled(window, 2), client.right - margin, margin + scaled(window, 22) };
    SelectObject(dc, s_title_font);
    SetTextColor(dc, foreground);
    DrawTextW(dc, L"Dumango Browser wird gestartet …", -1, &title_rect, DT_SINGLELINE | DT_LEFT | DT_TOP | DT_END_ELLIPSIS);

    RECT text_rect { title_rect.left, title_rect.bottom + scaled(window, 2), client.right - margin, title_rect.bottom + scaled(window, 40) };
    SelectObject(dc, s_text_font);
    SetTextColor(dc, secondary);
    DrawTextW(dc, L"Der erste Start nach dem Hochfahren kann etwas länger dauern, weil Windows die Programmdateien prüft.", -1,
        &text_rect, DT_WORDBREAK | DT_LEFT | DT_TOP);

    // A bar that runs from left to right, as there is no progress to tell.
    auto bar_top = client.bottom - margin - scaled(window, 4);
    RECT track_rect { margin, bar_top, client.right - margin, bar_top + scaled(window, 4) };
    auto track_brush = CreateSolidBrush(track);
    FillRect(dc, &track_rect, track_brush);
    DeleteObject(track_brush);

    auto width = track_rect.right - track_rect.left;
    auto segment = width / 4;
    auto position = static_cast<int>((s_animation_step * static_cast<unsigned>(width) / 40) % static_cast<unsigned>(width + segment)) - segment;
    auto segment_start = position > 0 ? position : 0;
    auto segment_end = position + segment < width ? position + segment : width;
    RECT segment_rect { track_rect.left + segment_start, track_rect.top, track_rect.left + segment_end, track_rect.bottom };
    if (segment_rect.right > segment_rect.left) {
        auto accent_brush = CreateSolidBrush(accent);
        FillRect(dc, &segment_rect, accent_brush);
        DeleteObject(accent_brush);
    }

    EndPaint(window, &paint_struct);
}

static void place_window(HWND window)
{
    auto width = scaled(window, 440);
    auto height = scaled(window, 136);
    MONITORINFO monitor {};
    monitor.cbSize = sizeof(monitor);
    GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTOPRIMARY), &monitor);
    auto& area = monitor.rcWork;
    SetWindowPos(window, nullptr, area.left + (area.right - area.left - width) / 2, area.top + (area.bottom - area.top - height) / 2, width,
        height, SWP_NOZORDER | SWP_NOACTIVATE);
}

static LRESULT CALLBACK window_procedure(HWND window, UINT message, WPARAM w_parameter, LPARAM l_parameter)
{
    switch (message) {
    case WM_CREATE:
        create_fonts(window);
        place_window(window);
        SetTimer(window, poll_timer, poll_interval_ms, nullptr);
        return 0;
    case WM_DPICHANGED:
        create_fonts(window);
        place_window(window);
        InvalidateRect(window, nullptr, TRUE);
        return 0;
    case WM_TIMER:
        if (browser_is_there_or_gone() || GetTickCount() - s_started_at > longest_time_ms) {
            DestroyWindow(window);
            return 0;
        }
        ++s_animation_step;
        InvalidateRect(window, nullptr, FALSE);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        paint(window);
        return 0;
    case WM_NCHITTEST: {
        // The window can be moved by dragging it anywhere.
        auto hit = DefWindowProcW(window, message, w_parameter, l_parameter);
        return hit == HTCLIENT ? HTCAPTION : hit;
    }
    case WM_KEYDOWN:
        if (w_parameter == VK_ESCAPE)
            DestroyWindow(window);
        return 0;
    case WM_DESTROY:
        KillTimer(window, poll_timer);
        PostQuitMessage(0);
        return 0;
    default:
        return DefWindowProcW(window, message, w_parameter, l_parameter);
    }
}

static bool start_browser(wchar_t const* own_command_line)
{
    wchar_t own_path[MAX_PATH * 4];
    auto length = GetModuleFileNameW(nullptr, own_path, ARRAYSIZE(own_path));
    if (length == 0 || length >= ARRAYSIZE(own_path))
        return false;
    for (auto* character = own_path + length; character > own_path; --character) {
        if (character[-1] == L'\\') {
            *character = L'\0';
            break;
        }
    }

    wchar_t browser_path[MAX_PATH * 4];
    if (lstrlenW(own_path) + lstrlenW(L"Ladybird.exe") + 1 > static_cast<int>(ARRAYSIZE(browser_path)))
        return false;
    lstrcpyW(browser_path, own_path);
    lstrcatW(browser_path, L"Ladybird.exe");

    // Everything after our own name goes on to the browser as it is.
    auto const* arguments = own_command_line;
    bool in_quotes = false;
    for (; *arguments; ++arguments) {
        if (*arguments == L'"')
            in_quotes = !in_quotes;
        else if (!in_quotes && (*arguments == L' ' || *arguments == L'\t'))
            break;
    }
    while (*arguments == L' ' || *arguments == L'\t')
        ++arguments;

    auto command_line_length = lstrlenW(browser_path) + lstrlenW(arguments) + 4;
    auto* command_line = static_cast<wchar_t*>(HeapAlloc(GetProcessHeap(), 0, command_line_length * sizeof(wchar_t)));
    if (!command_line)
        return false;
    lstrcpyW(command_line, L"\"");
    lstrcatW(command_line, browser_path);
    lstrcatW(command_line, L"\"");
    if (*arguments) {
        lstrcatW(command_line, L" ");
        lstrcatW(command_line, arguments);
    }

    STARTUPINFOW startup_info {};
    startup_info.cb = sizeof(startup_info);
    PROCESS_INFORMATION process_information {};
    auto started = CreateProcessW(browser_path, command_line, nullptr, nullptr, FALSE, 0, nullptr, own_path, &startup_info, &process_information);
    HeapFree(GetProcessHeap(), 0, command_line);
    if (!started)
        return false;

    CloseHandle(process_information.hThread);
    s_browser_process = process_information.hProcess;
    s_browser_process_id = process_information.dwProcessId;
    // The browser may bring its window to the front, although we were the one that the user clicked.
    AllowSetForegroundWindow(s_browser_process_id);
    return true;
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int)
{
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    auto const* own_command_line = GetCommandLineW();
    int argument_count = 0;
    if (auto** arguments = CommandLineToArgvW(own_command_line, &argument_count))
        LocalFree(arguments);
    auto has_arguments = argument_count > 1;

    // A click while the browser is still starting only brings the start window to the front. A launch with arguments,
    // such as the banking window's, still goes to the browser.
    auto mutex = CreateMutexW(nullptr, TRUE, mutex_name);
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS && !has_arguments) {
        if (auto window = FindWindowW(window_class_name, nullptr)) {
            ShowWindow(window, SW_SHOWNORMAL);
            SetForegroundWindow(window);
        }
        return 0;
    }

    s_started_at = GetTickCount();
    if (!start_browser(own_command_line)) {
        MessageBoxW(nullptr, L"Dumango Browser konnte nicht gestartet werden. Bitte installiere ihn erneut.", L"Dumango Browser",
            MB_OK | MB_ICONERROR);
        return 1;
    }

    // Most launches are quick, and need no window from us.
    while (GetTickCount() - s_started_at < quiet_time_ms) {
        if (browser_is_there_or_gone())
            return 0;
        Sleep(50);
    }

    wchar_t browser_path[MAX_PATH * 4];
    DWORD browser_path_length = ARRAYSIZE(browser_path);
    HICON icon = nullptr;
    HICON small_icon = nullptr;
    if (QueryFullProcessImageNameW(s_browser_process, 0, browser_path, &browser_path_length))
        ExtractIconExW(browser_path, 0, &icon, &small_icon, 1);

    WNDCLASSEXW window_class {};
    window_class.cbSize = sizeof(window_class);
    window_class.lpfnWndProc = window_procedure;
    window_class.hInstance = instance;
    window_class.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32650)) /* IDC_APPSTARTING */;
    window_class.hIcon = icon;
    window_class.hIconSm = small_icon;
    window_class.lpszClassName = window_class_name;
    if (!RegisterClassExW(&window_class))
        return 0;

    s_window = CreateWindowExW(WS_EX_APPWINDOW | WS_EX_TOPMOST, window_class_name, L"Dumango Browser wird gestartet", WS_POPUP | WS_BORDER,
        CW_USEDEFAULT, CW_USEDEFAULT, 440, 136, nullptr, nullptr, instance, nullptr);
    if (!s_window)
        return 0;
    ShowWindow(s_window, SW_SHOWNORMAL);
    UpdateWindow(s_window);

    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }

    if (s_title_font)
        DeleteObject(s_title_font);
    if (s_text_font)
        DeleteObject(s_text_font);
    if (icon)
        DestroyIcon(icon);
    if (small_icon)
        DestroyIcon(small_icon);
    CloseHandle(s_browser_process);
    if (mutex)
        CloseHandle(mutex);
    return 0;
}
