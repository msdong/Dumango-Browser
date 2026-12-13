/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibCore/BrowserVersion.h>
#include <AK/ByteBuffer.h>
#include <AK/ByteString.h>
#include <AK/Function.h>
#include <AK/Optional.h>
#include <AK/OwnPtr.h>
#include <AK/RefPtr.h>
#include <AK/String.h>
#include <AK/Time.h>
#include <AK/Vector.h>
#include <AK/Weakable.h>
#include <LibCore/Forward.h>
#include <LibRequests/Forward.h>
#include <LibURL/Forward.h>
#include <LibWebView/Export.h>

namespace WebView {

enum class InstallMethod : u8 {
    MacOSApp,
    DEB,
    RPM,
    Flatpak,
    AppImage,
    // The installer of the Windows release, which installs the browser for all users of the computer.
    WindowsInstaller,
    Source,
};

enum class Architecture : u8 {
    X86_64,
    AArch64,
    Other,
};

struct OSRelease {
    Optional<String> id;
    Optional<String> version_id;
    // https://www.freedesktop.org/software/systemd/man/latest/os-release.html#ID_LIKE=
    Vector<String> id_like;
};

struct SystemDescription {
    InstallMethod install_method { InstallMethod::Source };
    Architecture architecture { Architecture::Other };
    OSRelease os_release;
    Optional<String> macos_version;
};

struct AvailableUpdate {
    String version;
    InstallMethod install_method { InstallMethod::Source };
    // The browser can download and install the update itself: the signed feed names a package for this system.
    bool can_install { false };
};

// A package of a release that the browser installs itself, as the signed feed describes it.
struct UpdatePackage {
    String version;
    String url;
    String file_name;
    u64 size { 0 };
    ByteBuffer sha256;
};

// A downloaded package that matched the signed feed, with the SHA-256 that the feed gives for it, in hex. The
// installation checks it again on a copy of the package that only root can change.
struct DownloadedUpdatePackage {
    ByteString path;
    ByteString sha256;
};

enum class UpdateCheckTrigger : u8 {
    Automatic,
    UserInitiated,
    Debug,
};

struct UpdateCheckResult {
    enum class Kind : u8 {
        UpdateAvailable,
        UpToDate,
        DevelopmentBuild,
        Failed,
    };

    Kind kind { Kind::Failed };
    Optional<AvailableUpdate> update;
};

WEBVIEW_API OSRelease parse_os_release(StringView);
WEBVIEW_API Optional<InstallMethod> parse_package_format(StringView);
WEBVIEW_API SystemDescription describe_current_system();

#if defined(LADYBIRD_HAS_UPDATE_CHECK)

// A mirror on GitHub, which receives every release and the update feed as well. Its raw files lie on a host of their own.
#    define DUMANGO_GITHUB_REPOSITORY_URL "https://github.com/msdong/Dumango-Browser"
#    define DUMANGO_GITHUB_RAW_URL "https://raw.githubusercontent.com/msdong/Dumango-Browser/master"

constexpr StringView RELEASES_FEED_URL = DUMANGO_REPOSITORY_URL "/raw/branch/master/Meta/releases.json"sv;

// The feed lies in the repository on git.dumango.com, with mirrors on GitHub and Codeberg. Each forge serves it at one
// or more addresses, and one of them may answer slowly or not at all. The check tries them one after another; the
// signature and the serial make any of them as good as the first.
struct ReleaseFeedSource {
    StringView feed;
    StringView signature;
};
constexpr ReleaseFeedSource RELEASE_FEED_SOURCES[] = {
    { RELEASES_FEED_URL, DUMANGO_REPOSITORY_URL "/raw/branch/master/Meta/releases.json.sig"sv },
    { DUMANGO_REPOSITORY_URL "/media/branch/master/Meta/releases.json"sv, DUMANGO_REPOSITORY_URL "/media/branch/master/Meta/releases.json.sig"sv },
    { DUMANGO_GITHUB_RAW_URL "/Meta/releases.json"sv, DUMANGO_GITHUB_RAW_URL "/Meta/releases.json.sig"sv },
    { DUMANGO_LEGACY_REPOSITORY_URL "/raw/branch/master/Meta/releases.json"sv, DUMANGO_LEGACY_REPOSITORY_URL "/raw/branch/master/Meta/releases.json.sig"sv },
    { "https://codeberg.org/api/v1/repos/msdong/Dumango_Browser/raw/Meta/releases.json?ref=master"sv, "https://codeberg.org/api/v1/repos/msdong/Dumango_Browser/raw/Meta/releases.json.sig?ref=master"sv },
};

WEBVIEW_API Optional<Vector<u64>> parse_version(StringView);
WEBVIEW_API bool is_newer_version(StringView candidate, StringView current);
WEBVIEW_API ErrorOr<Optional<String>> newest_release_for_system(StringView releases_json, SystemDescription const&, Optional<UnixDateTime> published_before = {});
WEBVIEW_API AK::Duration time_until_next_update_check(UnixDateTime last_check, UnixDateTime now, AK::Duration interval);
WEBVIEW_API String release_page_url(StringView version);
WEBVIEW_API ErrorOr<Optional<UpdatePackage>> update_package_for_system(StringView releases_json, StringView version, SystemDescription const&);
// The addresses a package is downloaded from, in order: git.dumango.com as the signed feed names it, then the mirrors on
// GitHub and Codeberg. The SHA-256 from the signed feed decides whether what came from any of them counts.
WEBVIEW_API Vector<String> update_package_urls(UpdatePackage const&);
// https://theupdateframework.io/ in its essentials: the feed must carry a valid Ed25519 signature of the release key, may
// not have expired, and may not have a lower serial than the last one seen. Returns the feed's serial.
WEBVIEW_API ErrorOr<u64> verify_release_feed(ReadonlyBytes feed, StringView signature_base64, UnixDateTime now, Optional<u64> last_serial);

class WEBVIEW_API UpdateChecker : public Weakable<UpdateChecker> {
    AK_MAKE_NONCOPYABLE(UpdateChecker);
    AK_MAKE_NONMOVABLE(UpdateChecker);

public:
    AK_ALLOC_WITH_KMALLOC;

    explicit UpdateChecker(ByteString state_path);
    ~UpdateChecker();

    void start();
    void settings_changed();
    void check(UpdateCheckTrigger);
    void skip_version(String const&);
    Optional<UnixDateTime> last_check_time() const { return last_check(); }

    // Downloads the package of the update that the last check found into a directory of the browser's own, and checks
    // its size and SHA-256 against the signed feed. The checked package is what the callback gets.
    void download_update(String const& version, Function<void(u64 received, u64 total)> on_progress, Function<void(ErrorOr<DownloadedUpdatePackage>)> on_done);
    void cancel_download();

    Function<void(UpdateCheckResult const&, UpdateCheckTrigger)> on_result;

private:
    struct State {
        Optional<UnixDateTime> first_start;
        Optional<UnixDateTime> last_check;
        Optional<String> skipped_version;
        // The serial of the last signed feed, which a later feed may not go back behind.
        Optional<u64> feed_serial;
    };

    State read_state() const;
    void write_state(State const&) const;
    Optional<UnixDateTime> last_check() const;
    UnixDateTime next_check_waits_from() const;

    void schedule();
    void check_if_due();
    void receive(ReadonlyBytes);
    void stop_request(Error);
    void finish(ErrorOr<StringView> payload);
    void report(UpdateCheckResult const&, UpdateCheckTrigger);

    ByteString m_state_path;
    bool m_started { false };
    Optional<UnixDateTime> m_first_start;
    Optional<UnixDateTime> m_last_check;
    UnixDateTime m_check_started;

    RefPtr<Core::Timer> m_timer;
    RefPtr<Core::Timer> m_timeout;
    RefPtr<Requests::Request> m_request;
    ByteBuffer m_payload;
    RefPtr<Requests::Request> m_signature_request;
    void verify_and_finish(ByteBuffer payload);
    void start_feed_request();
    void try_next_source(Error);
    size_t m_source { 0 };
    double m_jitter_fraction { 0 };
    Vector<UpdateCheckTrigger> m_waiting_triggers;

    Optional<UpdatePackage> m_package;
    // The signed feed that named m_package, with its signature, for the root helper to check once more.
    ByteBuffer m_verified_feed;
    ByteBuffer m_verified_feed_signature;
    struct Download;
    OwnPtr<Download> m_download;
    void finish_download(ErrorOr<void>);
    void start_download_attempt(Optional<URL::URL> redirected);
    void try_next_mirror(Error);
    void restart_stall_timer();
};

#endif

}
