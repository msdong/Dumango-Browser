/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/AllOf.h>
#include <AK/Base64.h>
#include <AK/AnyOf.h>
#include <AK/CharacterTypes.h>
#include <AK/GenericShorthands.h>
#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/JsonValue.h>
#include <AK/LexicalPath.h>
#include <AK/StringBuilder.h>
#include <LibCore/BrowserVersion.h>
#include <AK/Hex.h>
#include <AK/Random.h>
#include <LibCrypto/Curves/EdwardsCurve.h>
#include <LibCrypto/Hash/Hash.h>
#include <LibCore/EventLoop.h>
#include <LibCore/DirIterator.h>
#include <LibCore/File.h>
#include <LibCore/System.h>
#include <LibCore/Timer.h>
#include <LibFileSystem/FileSystem.h>
#include <LibHTTP/HeaderList.h>
#include <LibRequests/NetworkError.h>
#include <LibRequests/Request.h>
#include <LibRequests/RequestClient.h>
#include <LibURL/Parser.h>
#include <LibWebCommon/Loader/UserAgent.h>
#include <LibWebCommon/WebView/Utilities.h>
#include <LibWebView/Application.h>
#include <LibWebView/Settings.h>
#include <LibWebView/UpdateCheck.h>
#include <LibWebView/Utilities.h>

#if defined(AK_OS_MACOS)
#    include <sys/sysctl.h>
#endif

#if defined(AK_OS_WINDOWS) && defined(LADYBIRD_HAS_UPDATE_CHECK)
#    include <AK/Windows.h>
#endif

namespace WebView {

#if defined(LADYBIRD_HAS_UPDATE_CHECK)

static constexpr size_t maximum_feed_size = 4 * MiB;
// NB: Someone waits for a check they asked for, so it gives up soon and says so; the list is a few kilobytes.
static constexpr auto request_timeout = AK::Duration::from_seconds(12);

// A timer waits at most this long, and then works out again how long until the next check is due.
static constexpr auto longest_timer_wait = AK::Duration::from_seconds(24 * 60 * 60);

// The system updates a package by itself, so an automatic check only reminds the user of a release that the system has
// left uninstalled for this long.
static constexpr auto package_update_grace_period = AK::Duration::from_seconds(14 * 24 * 60 * 60);

static constexpr i64 STATE_VERSION = 1;
static constexpr auto VERSION_KEY = "version"sv;
static constexpr auto FIRST_START_KEY = "firstStart"sv;
static constexpr auto LAST_CHECK_KEY = "lastCheck"sv;
static constexpr auto SKIPPED_VERSION_KEY = "skippedVersion"sv;
static constexpr auto FEED_SERIAL_KEY = "feedSerial"sv;
// The public half of the key the maintainers sign releases.json with; see Meta/sign_releases.py.
static constexpr u8 release_feed_public_key[32] = {
    0xdf, 0x4a, 0xea, 0x97, 0xa6, 0xf1, 0x59, 0x50, 0x41, 0x70, 0x4d, 0x42, 0x2e, 0x59, 0x1b, 0x2d,
    0xe4, 0x36, 0xc7, 0xae, 0x87, 0x8a, 0x75, 0xc5, 0x29, 0x63, 0x08, 0x02, 0x8c, 0x8a, 0x29, 0xc1
};

Optional<Vector<u64>> parse_version(StringView version)
{
    Vector<u64> parts;
    for (auto part : version.split_view('.', SplitBehavior::KeepEmpty)) {
        if (part.is_empty() || !all_of(part, is_ascii_digit))
            return {};
        auto number = part.to_number<u64>();
        if (!number.has_value())
            return {};
        parts.append(*number);
    }
    if (parts.is_empty())
        return {};
    return parts;
}

static int compare_versions(Vector<u64> const& a, Vector<u64> const& b)
{
    for (size_t i = 0; i < max(a.size(), b.size()); ++i) {
        auto a_part = i < a.size() ? a[i] : 0;
        auto b_part = i < b.size() ? b[i] : 0;
        if (a_part != b_part)
            return a_part < b_part ? -1 : 1;
    }
    return 0;
}

bool is_newer_version(StringView candidate, StringView current)
{
    auto candidate_version = parse_version(candidate);
    auto current_version = parse_version(current);
    if (!candidate_version.has_value() || !current_version.has_value())
        return false;
    return compare_versions(*candidate_version, *current_version) > 0;
}

#endif

// https://www.freedesktop.org/software/systemd/man/latest/os-release.html
OSRelease parse_os_release(StringView contents)
{
    OSRelease result;
    for (auto line : contents.lines()) {
        line = line.trim_whitespace();
        if (line.is_empty() || line.starts_with('#'))
            continue;

        auto equals = line.find('=');
        if (!equals.has_value())
            continue;
        auto key = line.substring_view(0, *equals);
        auto value = line.substring_view(*equals + 1);
        if (value.length() >= 2 && (value[0] == '"' || value[0] == '\'') && value[value.length() - 1] == value[0])
            value = value.substring_view(1, value.length() - 2);

        auto string = String::from_utf8(value);
        if (string.is_error())
            continue;
        if (key == "ID"sv)
            result.id = string.release_value();
        else if (key == "VERSION_ID"sv)
            result.version_id = string.release_value();
        else if (key == "ID_LIKE"sv) {
            for (auto like : string.value().bytes_as_string_view().split_view(' '))
                result.id_like.append(MUST(String::from_utf8(like)));
        }
    }
    return result;
}

Optional<InstallMethod> parse_package_format(StringView contents)
{
    auto format = contents.trim_whitespace();
    if (format == "DEB"sv)
        return InstallMethod::DEB;
    if (format == "RPM"sv)
        return InstallMethod::RPM;
    if (format == "NSIS"sv)
        return InstallMethod::WindowsInstaller;
    if (format == "AppImage"sv)
        return InstallMethod::AppImage;
    return {};
}

static InstallMethod current_install_method()
{
#if defined(AK_OS_MACOS)
    return InstallMethod::MacOSApp;
#else
#    if !defined(AK_OS_WINDOWS)
    if (FileSystem::exists("/.flatpak-info"sv))
        return InstallMethod::Flatpak;
#    endif

    // The Linux packages say which kind they are in a file of their own, which an archive of the same build lacks.
    auto marker = LexicalPath::join(s_ladybird_resource_root, "package-format"sv).string();
    if (auto file = Core::File::open(marker, Core::File::OpenMode::Read); !file.is_error()) {
        if (auto contents = file.value()->read_until_eof(); !contents.is_error()) {
            if (auto install_method = parse_package_format(contents.value()); install_method.has_value())
                return *install_method;
        }
    }
    return InstallMethod::Source;
#endif
}

static OSRelease current_os_release()
{
    for (auto path : { "/etc/os-release"sv, "/usr/lib/os-release"sv }) {
        auto file = Core::File::open(path, Core::File::OpenMode::Read);
        if (file.is_error())
            continue;
        auto contents = file.value()->read_until_eof();
        if (!contents.is_error())
            return parse_os_release(contents.value());
    }
    return {};
}

static Optional<String> current_macos_version()
{
#if defined(AK_OS_MACOS)
    char version[32] {};
    size_t size = sizeof(version);
    if (sysctlbyname("kern.osproductversion", version, &size, nullptr, 0) != 0)
        return {};
    auto string = String::from_utf8(StringView { version, strnlen(version, sizeof(version)) });
    if (string.is_error())
        return {};
    return string.release_value();
#else
    return {};
#endif
}


SystemDescription describe_current_system()
{
    SystemDescription system;
    system.install_method = current_install_method();
#if ARCH(X86_64)
    system.architecture = Architecture::X86_64;
#elif ARCH(AARCH64)
    system.architecture = Architecture::AArch64;
#endif
    if (!first_is_one_of(system.install_method, InstallMethod::MacOSApp, InstallMethod::Flatpak, InstallMethod::WindowsInstaller))
        system.os_release = current_os_release();
    system.macos_version = current_macos_version();
    return system;
}

#if defined(LADYBIRD_HAS_UPDATE_CHECK)

// releases.json names architectures the way that each kind of package does.
static Optional<StringView> architecture_name(InstallMethod install_method, Architecture architecture)
{
    if (architecture == Architecture::Other)
        return {};

    switch (install_method) {
    case InstallMethod::MacOSApp:
        return architecture == Architecture::AArch64 ? "arm64"sv : "x86_64"sv;
    case InstallMethod::DEB:
        return architecture == Architecture::AArch64 ? "arm64"sv : "amd64"sv;
    case InstallMethod::RPM:
    case InstallMethod::Flatpak:
    case InstallMethod::AppImage:
        return architecture == Architecture::AArch64 ? "aarch64"sv : "x86_64"sv;
    case InstallMethod::WindowsInstaller:
        return architecture == Architecture::AArch64 ? "arm64"sv : "x86_64"sv;
    case InstallMethod::Source:
        return {};
    }
    VERIFY_NOT_REACHED();
}

static bool contains_string(Optional<JsonArray const&> array, StringView string)
{
    return array.has_value() && any_of(array->values(), [&](JsonValue const& value) {
        return value.is_string() && value.as_string() == string;
    });
}

static bool repository_installs_on(Optional<JsonObject const&> repository, SystemDescription const& system, StringView architecture)
{
    if (!repository.has_value() || !system.os_release.id.has_value() || !system.os_release.version_id.has_value())
        return false;

    auto systems = repository->get_array("systems"sv);
    return systems.has_value() && any_of(systems->values(), [&](JsonValue const& value) {
        if (!value.is_object())
            return false;
        auto const& entry = value.as_object();
        auto id = entry.get_string("id"sv);
        auto version_id = entry.get_string("version_id"sv);
        return id.has_value() && *id == *system.os_release.id && version_id.has_value() && *version_id == *system.os_release.version_id
            && contains_string(entry.get_array("architectures"sv), architecture);
    });
}

static bool runs_on_macos_version(JsonObject const& download, Optional<String> const& macos_version)
{
    auto minimum = download.get_string("minimum_macos_version"sv);
    if (!minimum.has_value() || !macos_version.has_value())
        return true;

    auto minimum_version = parse_version(*minimum);
    auto current_version = parse_version(*macos_version);
    if (!minimum_version.has_value() || !current_version.has_value())
        return true;
    return compare_versions(*current_version, *minimum_version) >= 0;
}

// The largest package the browser downloads to update itself.
static constexpr u64 maximum_package_size = 1024 * MiB;

// A Linux package runs on the distributions and versions that its entry in the feed names.
static bool runs_on_linux_system(JsonObject const& download, SystemDescription const& system)
{
    // NB: An RPM is built for one version of its distribution. A Debian package that brings its own libraries runs
    //     on Debian and every distribution like it, such as Ubuntu and Linux Mint, which their os-release says.
    auto systems = download.get_array("systems"sv);
    return systems.has_value() && any_of(systems->values(), [&](JsonValue const& value) {
        if (!value.is_object())
            return false;
        auto const& entry = value.as_object();
        if (auto like = entry.get_string("id_like"sv); like.has_value())
            return *like == *system.os_release.id || system.os_release.id_like.contains_slow(*like);
        if (entry.get_string("id"sv) != *system.os_release.id)
            return false;
        // NB: A package built on one release runs on that release and the ones after it.
        if (auto minimum = entry.get_string("min_version_id"sv); minimum.has_value()) {
            auto wanted = parse_version(*minimum);
            auto installed = system.os_release.version_id.has_value() ? parse_version(*system.os_release.version_id) : Optional<Vector<u64>> {};
            return wanted.has_value() && installed.has_value() && compare_versions(*installed, *wanted) >= 0;
        }
        auto version_id = entry.get_string("version_id"sv);
        return !version_id.has_value() || version_id == system.os_release.version_id;
    });
}

// A package that the browser installs itself: one for the system's kind of package, distribution, version and
// architecture, from the repository's own releases, with the size and SHA-256 it must have.
static Optional<UpdatePackage> package_in_release(JsonObject const& release, SystemDescription const& system)
{
    auto is_deb = system.install_method == InstallMethod::DEB;
    auto is_windows = system.install_method == InstallMethod::WindowsInstaller;
    if (!first_is_one_of(system.install_method, InstallMethod::RPM, InstallMethod::DEB, InstallMethod::WindowsInstaller))
        return {};
    if (!is_windows && !system.os_release.id.has_value())
        return {};
    auto format = is_windows ? "exe"sv : is_deb ? "deb"sv : "rpm"sv;
    auto platform = is_windows ? "Windows"sv : "Linux"sv;
    auto architecture = architecture_name(system.install_method, system.architecture);
    auto version = release.get_string("version"sv);
    auto downloads = release.get_array("downloads"sv);
    if (!architecture.has_value() || !version.has_value() || !downloads.has_value())
        return {};

    for (auto const& value : downloads->values()) {
        if (!value.is_object())
            continue;
        auto const& download = value.as_object();
        if (download.get_string("platform"sv) != platform || download.get_string("format"sv) != format || download.get_string("architecture"sv) != *architecture)
            continue;
        // NB: The Windows installer runs on every Windows that the browser supports, so it names no systems.
        if (!is_windows && !runs_on_linux_system(download, system))
            continue;

        auto name = download.get_string("name"sv);
        auto url = download.get_string("url"sv);
        auto size = download.get_integer<u64>("size"sv);
        auto sha256 = download.get_string("sha256"sv);
        if (!name.has_value() || !url.has_value() || !size.has_value() || !sha256.has_value())
            continue;
        // NB: The feed is signed, and yet a package comes only from the repository's own releases, over HTTPS, under a
        //     plain file name of its kind.
        auto name_view = name->bytes_as_string_view();
        auto expected_url = MUST(String::formatted(DUMANGO_REPOSITORY_URL "/releases/download/{}/{}", *version, *name));
        auto extension = is_windows ? ".exe"sv : is_deb ? ".deb"sv : ".rpm"sv;
        if (name_view.contains('/') || name_view.contains('\\') || name_view.contains(':') || name_view.starts_with('.') || !name_view.ends_with(extension) || *url != expected_url)
            continue;
        if (*size == 0 || *size > maximum_package_size)
            continue;
        auto digest = decode_hex(sha256->bytes_as_string_view());
        if (digest.is_error() || digest.value().size() != 32)
            continue;
        return UpdatePackage { .version = *version, .url = *url, .file_name = *name, .size = *size, .sha256 = digest.release_value() };
    }
    return {};
}

static bool release_installs_on(JsonObject const& release, SystemDescription const& system)
{
    auto architecture = architecture_name(system.install_method, system.architecture);
    auto downloads = release.get_array("downloads"sv);
    auto repositories = release.get_object("repositories"sv);

    auto has_download = [&](auto matches) {
        return downloads.has_value() && any_of(downloads->values(), [&](JsonValue const& value) {
            return value.is_object() && matches(value.as_object());
        });
    };

    switch (system.install_method) {
    case InstallMethod::MacOSApp:
        return architecture.has_value() && has_download([&](JsonObject const& download) {
            return download.get_string("platform"sv) == "macOS"sv && download.get_string("architecture"sv) == *architecture
                && runs_on_macos_version(download, system.macos_version);
        });
    case InstallMethod::DEB:
        if (package_in_release(release, system).has_value())
            return true;
        return architecture.has_value() && repositories.has_value()
            && repository_installs_on(repositories->get_object("apt"sv), system, *architecture);
    case InstallMethod::RPM:
        if (package_in_release(release, system).has_value())
            return true;
        return architecture.has_value() && repositories.has_value()
            && repository_installs_on(repositories->get_object("rpm"sv), system, *architecture);
    case InstallMethod::Flatpak: {
        if (!architecture.has_value() || !repositories.has_value())
            return false;
        auto flatpak = repositories->get_object("flatpak"sv);
        return flatpak.has_value() && contains_string(flatpak->get_array("architectures"sv), *architecture);
    }
    case InstallMethod::AppImage:
        return architecture.has_value() && has_download([&](JsonObject const& download) {
            auto name = download.get_string("name"sv);
            return download.get_string("platform"sv) == "Linux"sv && download.get_string("architecture"sv) == *architecture
                && name.has_value() && name->bytes_as_string_view().ends_with(".AppImage"sv);
        });
    case InstallMethod::WindowsInstaller:
        return package_in_release(release, system).has_value();
    case InstallMethod::Source:
        return has_download([](JsonObject const& download) { return download.get_string("platform"sv) == "source"sv; });
    }
    VERIFY_NOT_REACHED();
}

ErrorOr<Optional<String>> newest_release_for_system(StringView releases_json, SystemDescription const& system, Optional<UnixDateTime> published_before)
{
    auto json = TRY(JsonValue::from_string(releases_json));
    if (!json.is_object())
        return Error::from_string_literal("releases.json is not a JSON object");
    auto releases = json.as_object().get_array("releases"sv);
    if (!releases.has_value())
        return Error::from_string_literal("releases.json lists no releases");

    Optional<String> newest;
    Vector<u64> newest_version;
    for (auto const& value : releases->values()) {
        if (!value.is_object())
            continue;
        auto const& release = value.as_object();
        auto version = release.get_string("version"sv);
        if (!version.has_value())
            continue;
        auto parsed_version = parse_version(*version);
        if (!parsed_version.has_value() || !release_installs_on(release, system))
            continue;
        if (published_before.has_value()) {
            auto published = UnixDateTime::parse("%Y-%m-%dT%H:%M:%SZ"sv, release.get_string("published"sv).value_or({}), true);
            if (!published.has_value() || *published > *published_before)
                continue;
        }
        if (!newest.has_value() || compare_versions(*parsed_version, newest_version) > 0) {
            newest = *version;
            newest_version = parsed_version.release_value();
        }
    }
    return newest;
}

ErrorOr<Optional<UpdatePackage>> update_package_for_system(StringView releases_json, StringView version, SystemDescription const& system)
{
    auto json = TRY(JsonValue::from_string(releases_json));
    if (!json.is_object())
        return Error::from_string_literal("releases.json is not a JSON object");
    auto releases = json.as_object().get_array("releases"sv);
    if (!releases.has_value())
        return Error::from_string_literal("releases.json lists no releases");
    for (auto const& value : releases->values()) {
        if (value.is_object() && value.as_object().get_string("version"sv) == version)
            return package_in_release(value.as_object(), system);
    }
    return Optional<UpdatePackage> {};
}

AK::Duration time_until_next_update_check(UnixDateTime last_check, UnixDateTime now, AK::Duration interval)
{
    auto elapsed = now - last_check;
    if (elapsed < AK::Duration::zero() || elapsed >= interval)
        return AK::Duration::zero();
    return interval - elapsed;
}

String release_page_url(StringView version)
{
    return MUST(String::formatted(DUMANGO_REPOSITORY_URL "/releases/tag/{}", version));
}

static AK::Duration update_check_interval()
{
    auto minutes = Application::settings().config_variable_as_integer<u32>(ConfigVariableID::UpdateCheckInterval);
    return AK::Duration::from_seconds(static_cast<i64>(minutes) * 60);
}

UpdateChecker::UpdateChecker(ByteString state_path)
    : m_state_path(move(state_path))
    , m_jitter_fraction(static_cast<double>(get_random_uniform(1001)) / 1000.0)
{
}

struct UpdateChecker::Download {
    AK_ALLOC_WITH_KMALLOC;

    UpdatePackage package;
    ByteBuffer feed;
    ByteBuffer feed_signature;
    ByteString path;
    OwnPtr<Core::File> file;
    Crypto::Hash::Hasher hasher { Crypto::Hash::HashKind::SHA256 };
    u64 received { 0 };
    RefPtr<Requests::Request> request;
    Function<void(u64, u64)> on_progress;
    Function<void(ErrorOr<DownloadedUpdatePackage>)> on_done;
};

UpdateChecker::~UpdateChecker()
{
    if (auto request = move(m_request))
        request->stop();
    cancel_download();
}

UpdateChecker::State UpdateChecker::read_state() const
{
    auto json = read_json_file(m_state_path);
    if (json.is_error() || json.value().get_integer<i64>(VERSION_KEY) != STATE_VERSION)
        return {};

    State state;
    if (auto first_start = json.value().get_integer<i64>(FIRST_START_KEY); first_start.has_value())
        state.first_start = UnixDateTime::from_milliseconds_since_epoch(*first_start);
    if (auto last_check = json.value().get_integer<i64>(LAST_CHECK_KEY); last_check.has_value())
        state.last_check = UnixDateTime::from_milliseconds_since_epoch(*last_check);
    if (auto skipped_version = json.value().get_string(SKIPPED_VERSION_KEY); skipped_version.has_value())
        state.skipped_version = *skipped_version;
    if (auto feed_serial = json.value().get_integer<u64>(FEED_SERIAL_KEY); feed_serial.has_value())
        state.feed_serial = *feed_serial;
    return state;
}

void UpdateChecker::write_state(State const& state) const
{
    JsonObject json;
    json.set(VERSION_KEY, STATE_VERSION);
    if (state.first_start.has_value())
        json.set(FIRST_START_KEY, state.first_start->milliseconds_since_epoch());
    if (state.last_check.has_value())
        json.set(LAST_CHECK_KEY, state.last_check->milliseconds_since_epoch());
    if (state.skipped_version.has_value())
        json.set(SKIPPED_VERSION_KEY, *state.skipped_version);
    if (state.feed_serial.has_value())
        json.set(FEED_SERIAL_KEY, *state.feed_serial);
    if (auto result = write_json_file(m_state_path, json); result.is_error())
        warnln("Unable to save the state of update checks: {}", result.error());
}

// The last check is kept here as well, so that one that could not be saved still counts. Once a check took place here,
// a saved check that lies ahead of now comes from a clock that was turned back, and a state file that cannot be written
// would otherwise keep making every check due at once.
Optional<UnixDateTime> UpdateChecker::last_check() const
{
    auto saved = read_state().last_check;
    if (!m_last_check.has_value())
        return saved;
    if (!saved.has_value() || *saved > UnixDateTime::now())
        return m_last_check;
    return max(*saved, *m_last_check);
}

// A first start waits for the interval as a check does, so that nothing is fetched before the user could turn checks off.
// Once a check took place here, it alone counts, as the state file may still hold a first start that it could not drop.
UnixDateTime UpdateChecker::next_check_waits_from() const
{
    auto epoch = UnixDateTime::epoch();
    if (m_last_check.has_value())
        return last_check().value_or(epoch);
    auto first_start = max(read_state().first_start.value_or(epoch), m_first_start.value_or(epoch));
    return max(last_check().value_or(epoch), first_start);
}

void UpdateChecker::start()
{
    if (!BROWSER_IS_RELEASE_BUILD)
        return;
    m_started = true;

    if (auto state = read_state(); !state.first_start.has_value() && !state.last_check.has_value()) {
        state.first_start = m_first_start = UnixDateTime::now();
        write_state(state);
    }
    schedule();
}

void UpdateChecker::settings_changed()
{
    if (m_started)
        schedule();
}

void UpdateChecker::schedule()
{
    if (m_timer)
        m_timer->stop();
    if (!m_started || !Application::settings().automatic_update_checks_allowed())
        return;

    // NB: A share of up to a tenth of the interval, at most half an hour, picked once per run, keeps browsers that
    //     started together from asking at the same moment.
    auto interval = update_check_interval();
    auto jitter = AK::Duration::from_milliseconds(static_cast<i64>(m_jitter_fraction * static_cast<double>(min<i64>(interval.to_milliseconds() / 10, 30 * 60 * 1000))));
    auto wait = min(time_until_next_update_check(next_check_waits_from(), UnixDateTime::now(), interval + jitter), longest_timer_wait);

    m_timer = Core::Timer::create_single_shot(wait, [weak_this = make_weak_ptr()] {
        if (weak_this)
            weak_this->check_if_due();
    });
    m_timer->start();
}

void UpdateChecker::check_if_due()
{
    if (!m_started || !Application::settings().automatic_update_checks_allowed())
        return;

    // Another instance of Ladybird may have checked meanwhile.
    if (time_until_next_update_check(next_check_waits_from(), UnixDateTime::now(), update_check_interval()) > AK::Duration::zero()) {
        schedule();
        return;
    }
    check(UpdateCheckTrigger::Automatic);
}

void UpdateChecker::check(UpdateCheckTrigger trigger)
{
    if (trigger == UpdateCheckTrigger::UserInitiated && !BROWSER_IS_RELEASE_BUILD) {
        report({ .kind = UpdateCheckResult::Kind::DevelopmentBuild, .update = {} }, trigger);
        return;
    }

    if (!m_waiting_triggers.contains_slow(trigger))
        m_waiting_triggers.append(trigger);
    if (m_request || m_signature_request)
        return;

    m_check_started = UnixDateTime::now();
    m_source = 0;
    start_feed_request();
}

void UpdateChecker::try_next_source(Error error)
{
    warnln("Unable to check for updates at {}: {}", RELEASE_FEED_SOURCES[m_source].feed, error);
    if (++m_source < array_size(RELEASE_FEED_SOURCES)) {
        start_feed_request();
        return;
    }
    finish(move(error));
}

void UpdateChecker::start_feed_request()
{
    auto client = Application::request_server_client(IsPrivate::No);
    if (client.is_error()) {
        finish(client.release_error());
        return;
    }

    // NB: The check asks for the signed release list and nothing else: it tells no server which system runs the
    //     browser, how it was installed, or how often it checks.
    auto headers = HTTP::HeaderList::create();
    headers->set({ "User-Agent"sv, Web::default_user_agent });
    m_request = client.value()->start_request("GET"sv, URL::Parser::basic_parse(RELEASE_FEED_SOURCES[m_source].feed).release_value(), {}, *headers, {},
        HTTP::CacheMode::NoStore, HTTP::Cookie::IncludeCredentials::No);
    if (!m_request) {
        try_next_source(Error::from_string_literal("Unable to start the request for releases.json"));
        return;
    }

    m_timeout = Core::Timer::create_single_shot(request_timeout, [weak_this = make_weak_ptr()] {
        if (weak_this && weak_this->m_request)
            weak_this->stop_request(Error::from_string_literal("The request for releases.json timed out"));
    });
    m_timeout->start();

    // The body is taken as it arrives, so that one larger than any releases.json stops the request before it grows any
    // further.
    m_payload.clear();
    m_request->set_unbuffered_request_callbacks(
        [weak_this = make_weak_ptr()](NonnullRefPtr<HTTP::HeaderList>, Optional<u32> response_code, Optional<String> const&, Requests::CacheState) {
            if (!weak_this || !weak_this->m_request)
                return;
            if (!response_code.has_value() || *response_code < 200 || *response_code >= 300) {
                warnln("Unable to check for updates: received HTTP status {}", response_code.value_or(0));
                weak_this->stop_request(Error::from_string_literal("The server did not send releases.json"));
            }
        },
        [weak_this = make_weak_ptr()](Requests::ResponseData data) {
            if (weak_this)
                weak_this->receive(data.bytes());
        },
        [weak_this = make_weak_ptr()](Core::ImmutableBytes data) {
            if (weak_this)
                weak_this->receive(data.bytes());
        },
        [weak_this = make_weak_ptr()](u64, Requests::RequestTimingInfo const&, Optional<Requests::NetworkError> network_error) {
            if (!weak_this || !weak_this->m_request)
                return;

            // A request cannot be destroyed from inside its own callback.
            Core::deferred_invoke([request = move(weak_this->m_request)] { });

            auto payload = move(weak_this->m_payload);
            if (network_error.has_value()) {
                warnln("Unable to check for updates: {}", Requests::network_error_to_string(*network_error));
                weak_this->try_next_source(Error::from_string_literal("The request for releases.json failed"));
            } else {
                weak_this->verify_and_finish(move(payload));
            }
        });
}

ErrorOr<u64> verify_release_feed(ReadonlyBytes feed, StringView signature_base64, UnixDateTime now, Optional<u64> last_serial)
{
    auto signature = TRY(decode_base64(signature_base64.trim_whitespace()));
    if (signature.size() != 64 || !TRY(Crypto::Curves::ed25519_verify({ release_feed_public_key, sizeof(release_feed_public_key) }, signature, feed)))
        return Error::from_string_literal("releases.json does not carry a valid signature");

    auto json = TRY(JsonValue::from_string(feed));
    if (!json.is_object())
        return Error::from_string_literal("releases.json is not a JSON object");
    auto serial = json.as_object().get_integer<u64>("serial"sv);
    auto expires = json.as_object().get_string("expires"sv);
    if (!serial.has_value() || !expires.has_value())
        return Error::from_string_literal("releases.json names no serial or expiry");
    auto expiry = UnixDateTime::parse("%Y-%m-%dT%H:%M:%SZ"sv, expires->bytes_as_string_view(), true);
    if (!expiry.has_value() || *expiry <= now)
        return Error::from_string_literal("releases.json has expired");
    if (last_serial.has_value() && *serial < *last_serial)
        return Error::from_string_literal("releases.json is older than the one seen before");
    return *serial;
}

// The signature is fetched beside the feed and checked before anything of the feed counts.
void UpdateChecker::verify_and_finish(ByteBuffer payload)
{
    auto client = Application::request_server_client(IsPrivate::No);
    auto url = URL::Parser::basic_parse(RELEASE_FEED_SOURCES[m_source].signature);
    if (client.is_error() || !url.has_value()) {
        try_next_source(Error::from_string_literal("Unable to start the request for the signature of releases.json"));
        return;
    }
    auto headers = HTTP::HeaderList::create();
    headers->set({ "User-Agent"sv, Web::default_user_agent });
    m_signature_request = client.value()->start_request("GET"sv, *url, {}, *headers, {}, HTTP::CacheMode::NoStore, HTTP::Cookie::IncludeCredentials::No);
    if (!m_signature_request) {
        try_next_source(Error::from_string_literal("Unable to start the request for the signature of releases.json"));
        return;
    }
    m_timeout = Core::Timer::create_single_shot(request_timeout, [weak_this = make_weak_ptr()] {
        if (!weak_this || !weak_this->m_signature_request)
            return;
        auto request = move(weak_this->m_signature_request);
        request->stop();
        Core::deferred_invoke([request = move(request)] { });
        weak_this->try_next_source(Error::from_string_literal("The request for the signature of releases.json timed out"));
    });
    m_timeout->start();
    m_signature_request->set_buffered_request_finished_callback(
        [weak_this = make_weak_ptr(), payload = move(payload)](u64, Requests::RequestTimingInfo const&, Optional<Requests::NetworkError> const& network_error, NonnullRefPtr<HTTP::HeaderList>, Optional<u32> response_code, Optional<String>, Requests::CacheState, Core::ImmutableBytes signature) mutable {
            if (!weak_this || !weak_this->m_signature_request)
                return;
            if (weak_this->m_timeout)
                weak_this->m_timeout->stop();
            Core::deferred_invoke([request = move(weak_this->m_signature_request)] { });
            if (network_error.has_value() || response_code != 200u || signature.size() > 1024) {
                weak_this->try_next_source(Error::from_string_literal("The signature of releases.json could not be fetched"));
                return;
            }
            auto state = weak_this->read_state();
            auto serial = verify_release_feed(payload, StringView { signature.bytes() }, UnixDateTime::now(), state.feed_serial);
            if (serial.is_error()) {
                weak_this->try_next_source(serial.release_error());
                return;
            }
            state.feed_serial = serial.value();
            weak_this->write_state(state);
            weak_this->m_verified_feed = MUST(ByteBuffer::copy(payload.bytes()));
            weak_this->m_verified_feed_signature = MUST(ByteBuffer::copy(signature.bytes()));
            weak_this->finish(StringView { payload.bytes() });
        });
}

void UpdateChecker::receive(ReadonlyBytes data)
{
    if (!m_request)
        return;
    if (data.size() > maximum_feed_size - m_payload.size()) {
        stop_request(Error::from_string_literal("releases.json is too large"));
        return;
    }
    if (auto result = m_payload.try_append(data); result.is_error())
        stop_request(result.release_error());
}

void UpdateChecker::stop_request(Error error)
{
    if (auto request = move(m_request)) {
        request->stop();

        // A request cannot be destroyed from inside its own callback.
        Core::deferred_invoke([request = move(request)] { });
    }
    m_payload.clear();
    try_next_source(move(error));
}

void UpdateChecker::finish(ErrorOr<StringView> payload)
{
    if (m_timeout)
        m_timeout->stop();
    m_timeout = nullptr;
    auto triggers = move(m_waiting_triggers);

    auto system = describe_current_system();
    auto is_package = first_is_one_of(system.install_method, InstallMethod::DEB, InstallMethod::RPM, InstallMethod::Flatpak);
    Optional<String> newest;
    Optional<String> overdue;
    auto succeeded = false;
    if (payload.is_error()) {
        warnln("Unable to check for updates: {}", payload.error());
    } else if (auto release = newest_release_for_system(payload.value(), system); release.is_error()) {
        warnln("Unable to check for updates: {}", release.error());
    } else {
        newest = release.release_value();
        m_package = {};
        if (newest.has_value())
            m_package = update_package_for_system(payload.value(), *newest, system).value_or({});
        // NB: A package that the browser installs itself is not one that the system's updater brings.
        overdue = is_package && !m_package.has_value() ? MUST(newest_release_for_system(payload.value(), system, UnixDateTime::now() - package_update_grace_period)) : newest;
        succeeded = true;
    }

    // A check that failed is tried again once the interval has passed, like one that succeeded. A check took place when
    // it started, as that is when it counted the installation. Later checks wait from it alone, as a first start that the
    // clock was turned back past would otherwise make every check due at once.
    if (BROWSER_IS_RELEASE_BUILD) {
        auto state = read_state();
        state.first_start = m_first_start = {};
        state.last_check = m_last_check = m_check_started;
        write_state(state);
    }

    // An automatic check of a package reminds the user once a release has gone uninstalled for the grace period, and then
    // names the newest release, as that is the one that the system's updater installs.
    for (auto trigger : triggers) {
        UpdateCheckResult result;
        auto outdated_by = trigger == UpdateCheckTrigger::Automatic ? overdue : newest;
        if (!succeeded)
            result.kind = UpdateCheckResult::Kind::Failed;
        else if (outdated_by.has_value() && (trigger == UpdateCheckTrigger::Debug || is_newer_version(*outdated_by, BROWSER_VERSION ""sv)))
            result = { .kind = UpdateCheckResult::Kind::UpdateAvailable, .update = AvailableUpdate { *newest, system.install_method, m_package.has_value() } };
        else
            result.kind = UpdateCheckResult::Kind::UpToDate;
        report(result, trigger);
    }
    schedule();
}

void UpdateChecker::report(UpdateCheckResult const& result, UpdateCheckTrigger trigger)
{
    if (trigger == UpdateCheckTrigger::Automatic) {
        if (result.kind != UpdateCheckResult::Kind::UpdateAvailable)
            return;
        if (read_state().skipped_version == result.update->version)
            return;
    }
    if (on_result)
        on_result(result, trigger);
}

void UpdateChecker::skip_version(String const& version)
{
    auto state = read_state();
    state.skipped_version = version;
    write_state(state);
}

// NB: The package goes into a directory that only the user can read and write, under a name of the browser's own, and
//     counts only once its size and SHA-256 match what the signed feed says.
void UpdateChecker::download_update(String const& version, Function<void(u64, u64)> on_progress, Function<void(ErrorOr<DownloadedUpdatePackage>)> on_done)
{
    if (m_download) {
        on_done(Error::from_string_literal("An update is already being downloaded"));
        return;
    }
    if (!m_package.has_value() || m_package->version != version) {
        on_done(Error::from_string_literal("The update is not known from a signed release list"));
        return;
    }

    auto directory = LexicalPath::join(LexicalPath { m_state_path }.dirname(), "Updates"sv).string();
    if (auto result = Core::System::mkdir(directory, 0700); result.is_error() && result.error().code() != EEXIST) {
        on_done(result.release_error());
        return;
    }
    if (auto result = Core::System::chmod(directory, 0700); result.is_error()) {
        on_done(result.release_error());
        return;
    }
    // Packages of earlier updates are of no further use.
    Core::DirIterator iterator { directory, Core::DirIterator::SkipParentAndBaseDir };
    while (iterator.has_next()) {
        auto name = iterator.next_path();
        if (name.ends_with(".rpm"sv) || name.ends_with(".deb"sv) || name.ends_with(".exe"sv) || name.ends_with(".part"sv) || name.ends_with(".releases.json"sv) || name.ends_with(".releases.json.sig"sv))
            (void)Core::System::unlink(LexicalPath::join(directory, name).string());
    }

    auto download = make<Download>();
    download->package = *m_package;
    download->feed = MUST(ByteBuffer::copy(m_verified_feed));
    download->feed_signature = MUST(ByteBuffer::copy(m_verified_feed_signature));
    download->path = LexicalPath::join(directory, ByteString::formatted("{}.part", m_package->file_name)).string();
    auto file = Core::File::open(download->path, Core::File::OpenMode::Write | Core::File::OpenMode::Truncate | Core::File::OpenMode::NoFollow, 0600);
    if (file.is_error()) {
        on_done(file.release_error());
        return;
    }
    download->file = file.release_value();
    download->on_progress = move(on_progress);
    download->on_done = move(on_done);

    auto client = Application::request_server_client(IsPrivate::No);
    auto url = URL::Parser::basic_parse(download->package.url);
    if (client.is_error() || !url.has_value()) {
        m_download = move(download);
        finish_download(Error::from_string_literal("Unable to start the download of the update"));
        return;
    }
    auto headers = HTTP::HeaderList::create();
    headers->set({ "User-Agent"sv, Web::default_user_agent });
    download->request = client.value()->start_request("GET"sv, *url, {}, *headers, {}, HTTP::CacheMode::NoStore, HTTP::Cookie::IncludeCredentials::No);
    m_download = move(download);
    if (!m_download->request) {
        finish_download(Error::from_string_literal("Unable to start the download of the update"));
        return;
    }

    auto receive = [weak_this = make_weak_ptr()](ReadonlyBytes data) {
        if (!weak_this || !weak_this->m_download)
            return;
        auto& download = *weak_this->m_download;
        if (data.size() > download.package.size - download.received) {
            weak_this->finish_download(Error::from_string_literal("The update is larger than the release list says"));
            return;
        }
        if (auto result = download.file->write_until_depleted(data); result.is_error()) {
            weak_this->finish_download(result.release_error());
            return;
        }
        download.hasher.update(data);
        download.received += data.size();
        if (download.on_progress)
            download.on_progress(download.received, download.package.size);
    };
    m_download->request->set_unbuffered_request_callbacks(
        [weak_this = make_weak_ptr()](NonnullRefPtr<HTTP::HeaderList>, Optional<u32> response_code, Optional<String> const&, Requests::CacheState) {
            if (weak_this && weak_this->m_download && response_code != 200u)
                weak_this->finish_download(Error::from_string_literal("The server did not send the update"));
        },
        [receive](Requests::ResponseData data) { receive(data.bytes()); },
        [receive](Core::ImmutableBytes data) { receive(data.bytes()); },
        [weak_this = make_weak_ptr()](u64, Requests::RequestTimingInfo const&, Optional<Requests::NetworkError> network_error) {
            if (!weak_this || !weak_this->m_download)
                return;
            if (network_error.has_value()) {
                weak_this->finish_download(Error::from_string_literal("The download of the update failed"));
                return;
            }
            weak_this->finish_download({});
        });
}

void UpdateChecker::cancel_download()
{
    if (!m_download)
        return;
    auto download = move(m_download);
    if (auto request = move(download->request)) {
        request->stop();
        Core::deferred_invoke([request = move(request)] { });
    }
    download->file = nullptr;
    (void)Core::System::unlink(download->path);
}

void UpdateChecker::finish_download(ErrorOr<void> result)
{
    auto download = move(m_download);
    if (!download)
        return;
    if (auto request = move(download->request)) {
        request->stop();
        // A request cannot be destroyed from inside its own callback.
        Core::deferred_invoke([request = move(request)] { });
    }
    download->file = nullptr;

    auto fail = [&](Error error) {
        (void)Core::System::unlink(download->path);
        download->on_done(move(error));
    };
    if (result.is_error())
        return fail(result.release_error());
    if (download->received != download->package.size)
        return fail(Error::from_string_literal("The update does not have the size that the release list says"));
    auto digest = download->hasher.finish();
    if (digest.bytes() != download->package.sha256.bytes())
        return fail(Error::from_string_literal("The update does not have the SHA-256 that the release list says"));

    auto path = LexicalPath::join(LexicalPath { download->path }.dirname(), download->package.file_name).string();

    // The helper that installs the package as root checks the feed's signature itself, so that only a package of a
    // signed release reaches root, whoever starts the helper. The feed and its signature lie beside the package.
    auto write_beside_package = [&](StringView suffix, ReadonlyBytes contents) -> ErrorOr<void> {
        auto file = TRY(Core::File::open(ByteString::formatted("{}{}", path, suffix), Core::File::OpenMode::Write | Core::File::OpenMode::Truncate | Core::File::OpenMode::NoFollow, 0600));
        TRY(file->write_until_depleted(contents));
        return {};
    };
    if (download->feed.is_empty() || download->feed_signature.is_empty())
        return fail(Error::from_string_literal("The signed release list of the update is missing"));
    if (auto written = write_beside_package(".releases.json"sv, download->feed); written.is_error())
        return fail(written.release_error());
    if (auto written = write_beside_package(".releases.json.sig"sv, download->feed_signature); written.is_error())
        return fail(written.release_error());

    if (auto renamed = Core::System::rename(download->path, path); renamed.is_error())
        return fail(renamed.release_error());
    download->on_done(DownloadedUpdatePackage { move(path), encode_hex(download->package.sha256.bytes()) });
}

#endif

}
