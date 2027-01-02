/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/LexicalPath.h>
#include <Hub/Application.h>
#include <Hub/ConnectionFromUI.h>
#include <Hub/Proxies.h>
#include <LibCore/CrashHandler.h>
#include <LibCore/GeolocationProvider.h>
#include <LibCore/Process.h>
#include <LibDatabase/Database.h>
#include <LibIPC/StartupTransport.h>
#include <LibMain/Main.h>
#include <LibThreading/Thread.h>
#include <LibWebView/BergamotTranslator.h>
#include <LibWebView/BrowserProcess.h>
#include <LibWebView/FileDownloader.h>
#include <LibWebView/Utilities.h>

#if !defined(AK_OS_WINDOWS)
#    include <sys/stat.h>
#endif

#if defined(AK_OS_MACOS) || defined(AK_OS_BSD_GENERIC)
#    include <sys/event.h>
#elif defined(AK_OS_LINUX)
#    include <poll.h>
#    include <sys/prctl.h>
#    include <sys/resource.h>
#    include <sys/syscall.h>
#endif
#if defined(AK_OS_WINDOWS)
#    include <AK/Windows.h>
#endif
#if !defined(AK_OS_WINDOWS)
#    include <errno.h>
#    include <signal.h>
#    include <unistd.h>
#endif

#if !defined(AK_OS_WINDOWS)
// How long the Hub may take to end by itself once the UI is gone.
static constexpr u32 seconds_to_outlive_the_ui = 10;
// How long it may take on top of that while it saves what the user did to a disk that is busy.
static constexpr u32 seconds_to_finish_writing = 300;

static void wait_for_process_to_exit(pid_t pid)
{
#    if defined(AK_OS_MACOS) || defined(AK_OS_BSD_GENERIC)
    auto queue = kqueue();
    if (queue >= 0) {
        struct kevent change {};
        EV_SET(&change, pid, EVFILT_PROC, EV_ADD | EV_ONESHOT, NOTE_EXIT, 0, nullptr);
        struct kevent event {};
        for (;;) {
            auto count = kevent(queue, &change, 1, &event, 1, nullptr);
            // NB: A process that is gone already cannot be watched. That, like any other failure to watch, is
            //     reported as an event when there is room for one.
            auto failed_to_watch = count > 0 && (event.flags & EV_ERROR) != 0;
            auto error = failed_to_watch ? static_cast<int>(event.data) : errno;
            if ((count > 0 && !failed_to_watch) || ((count < 0 || failed_to_watch) && error == ESRCH)) {
                (void)close(queue);
                return;
            }
            if (failed_to_watch || (count < 0 && error != EINTR))
                break;
        }
        (void)close(queue);
    }
#    elif defined(AK_OS_LINUX)
    auto process_fd = static_cast<int>(syscall(SYS_pidfd_open, pid, 0));
    if (process_fd >= 0) {
        // NB: The descriptor of a process becomes readable once the process has exited.
        pollfd poll_fd { .fd = process_fd, .events = POLLIN, .revents = 0 };
        while (poll(&poll_fd, 1, -1) < 0 && errno == EINTR)
            ;
        (void)close(process_fd);
        return;
    }
    if (errno == ESRCH)
        return;
#    endif

    // NB: Without a way to be told of the exit, look for the process now and then.
    while (kill(pid, 0) == 0 || errno != ESRCH)
        sleep(1);
}
#endif

// The Hub ends when the UI does, which it learns from its connection to the UI. It does not learn that while it has
// not taken that connection yet, or while its main thread waits for something else. A Hub that the UI left behind has
// no window to tell the user of it, yet it keeps its helpers running and the profile to itself. So this watches the UI
// from a thread of its own, and ends a Hub that does not end by itself.
static void end_with_ui_process([[maybe_unused]] Main::Arguments const& arguments)
{
    // FIXME: Do this on Windows as well.
#if !defined(AK_OS_WINDOWS)
    // NB: This starts before the arguments are parsed, as that is where the Hub may begin to wait.
    Optional<pid_t> ui_pid;
    for (auto argument : arguments.strings) {
        if (argument.starts_with("--ui-pid="sv))
            ui_pid = argument.substring_view("--ui-pid="sv.length()).to_number<pid_t>();
    }
    if (!ui_pid.has_value() || *ui_pid <= 0)
        return;

    auto watcher = Threading::Thread::construct("UIExitWatcher"sv, [pid = *ui_pid]() -> intptr_t {
        wait_for_process_to_exit(pid);
        sleep(seconds_to_outlive_the_ui);
        for (u32 i = 0; i < seconds_to_finish_writing && Database::Database::has_unwritten_changes(); ++i)
            sleep(1);
        // NB: Nothing is logged here, as a Hub that is stuck writing to its output would keep us from ending it.
        Core::Process::terminate_immediately(1);
    });
    watcher->start();
    watcher->detach();
#endif
}

// The Hub holds the profile's passwords, passkeys and cookies, so it gives up what it never needs: it cannot gain rights
// through a program it starts, writes no core file with those secrets in it, lets no other program read its memory, and
// loads no DLL that Windows would inject into every process. Its helpers inherit the first two.
static void reduce_privileges()
{
#if defined(AK_OS_LINUX)
    if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) < 0)
        warnln("Unable to keep the Hub from gaining rights: {}", strerror(errno));
    rlimit no_core_file {};
    if (setrlimit(RLIMIT_CORE, &no_core_file) < 0)
        warnln("Unable to keep the Hub from writing core files: {}", strerror(errno));
    // NB: Other programs of the user cannot attach to the Hub and read the unlocked keys out of its memory either.
    //     Crash reports still need to read the Hub's own stack, which can no longer be opened once it is not dumpable.
    Core::CrashHandler::open_own_memory_before_hardening();
    if (prctl(PR_SET_DUMPABLE, 0, 0, 0, 0) < 0)
        warnln("Unable to keep other programs out of the Hub's memory: {}", strerror(errno));
#elif defined(AK_OS_WINDOWS)
    PROCESS_MITIGATION_EXTENSION_POINT_DISABLE_POLICY extension_points {};
    extension_points.DisableExtensionPoints = 1;
    if (!SetProcessMitigationPolicy(ProcessExtensionPointDisablePolicy, &extension_points, sizeof(extension_points)))
        warnln("Unable to keep extension DLLs out of the Hub: {}", GetLastError());
    // Nor DLLs from network shares or from beside a file the user opened in place of the system's own.
    PROCESS_MITIGATION_IMAGE_LOAD_POLICY image_load {};
    image_load.NoRemoteImages = 1;
    image_load.PreferSystem32Images = 1;
    if (!SetProcessMitigationPolicy(ProcessImageLoadPolicy, &image_load, sizeof(image_load)))
        warnln("Unable to keep remote DLLs out of the Hub: {}", GetLastError());
#endif
}

ErrorOr<int> ladybird_main(Main::Arguments arguments)
{
    AK::set_rich_debug_enabled(true);
    // NB: A Hub started on its own (headless, by WebDriver) does not inherit the address from the UI.
    WebView::use_standard_system_bus_address();
    reduce_privileges();
#if !defined(AK_OS_WINDOWS)
    // The profile holds the user's history, cookies and passwords, which no one else on the system may read, so what
    // the browser creates in it is the user's alone. A download still gets the permissions the user gives new files.
    WebView::FileDownloader::set_user_file_creation_mask(umask(077));
#endif

    end_with_ui_process(arguments);

    auto application = TRY(Hub::Application::create(arguments, nullptr));
    if (application->browser_is_unresponsive()) {
        warnln("Dumango Browser is already running with this profile, but it is not responding");
        return WebView::BrowserProcess::unresponsive_browser_exit_status;
    }
    if (application->should_exit_after_profile_coordination()) {
        outln("Opening in existing process");
        return 0;
    }

    // Headless mode runs on its own, with no UI to serve.
    RefPtr<Hub::ConnectionFromUI> connection;
    if (!Hub::Application::browser_options().headless_mode.has_value()) {
        auto transport = TRY(IPC::take_over_startup_transport(application->ui_mach_server_name()));
        connection = Hub::ConnectionFromUI::construct(move(transport));

        // NB: Translating and finding the location need a run loop on macOS, and the UI is the process that has one.
        if (application->ui_has_translator())
            application->set_translator(make<Hub::TranslatorInUI>());
#if defined(AK_OS_LINUX)
        // NB: Linux has no translator of its own, so the browser translates on this device with Bergamot, where it has
        //     its helper and the profile keeps the models.
        else if (application->has_profile())
            application->set_translator(WebView::BergamotTranslator::create(LexicalPath::join(application->profile().paths().data, "TranslationModels"sv).string()));
#endif
        if (auto const* info = application->ui_info(); info && info->has_spell_checker)
            application->set_spell_checker(make<Hub::SpellCheckerInUI>(info->spell_checker_learns_for_every_tag, info->spell_checker_can_suggest));
        Core::GeolocationProvider::set_provider_functions(
            []() -> ErrorOr<NonnullOwnPtr<Core::GeolocationProvider>> { return make<Hub::GeolocationProviderInUI>(); },
            [] { return Hub::Application::the().ui_has_location_source(); });
        // NB: The services were launched before the location source was known, so every site's location permission
        //     still read as denied: what was decided before (a site the user allowed) would not apply.
        application->location_source_changed();
    }

    auto exit_status = application->execute();
    if (connection)
        connection->detach();
    return exit_status;
}
