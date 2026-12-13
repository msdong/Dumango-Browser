/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibTest/TestCase.h>
#include <LibWebView/UpdateCheck.h>

using WebView::Architecture;
using WebView::InstallMethod;
using WebView::SystemDescription;

static constexpr auto RELEASES = R"~~~({
  "format": 1,
  "releases": [
    {
      "version": "2026.47.0",
      "published": "2026-11-20T12:00:00Z",
      "downloads": [
        { "platform": "source", "name": "ladybird-2026.47.0-source.tar.xz" },
        { "platform": "Linux", "architecture": "x86_64", "name": "ladybird-2026.47.0-Linux-x86_64.tar.xz" }
      ],
      "repositories": {
        "apt": {
          "systems": [
            { "system": "Ubuntu 26.10", "id": "ubuntu", "version_id": "26.10", "suite": "stonking", "architectures": ["amd64"] }
          ]
        }
      }
    },
    {
      "version": "2026.46.10",
      "published": "2026-11-10T12:00:00Z",
      "downloads": [
        { "platform": "source", "name": "ladybird-2026.46.10-source.tar.xz" },
        { "platform": "macOS", "architecture": "arm64", "name": "ladybird-2026.46.10-macOS-arm64.dmg", "minimum_macos_version": "15.0" },
        { "platform": "Linux", "architecture": "x86_64", "name": "ladybird-2026.46.10-Linux-x86_64.AppImage" }
      ],
      "repositories": {
        "apt": {
          "systems": [
            { "system": "Ubuntu 26.04", "id": "ubuntu", "version_id": "26.04", "suite": "resolute", "architectures": ["amd64", "arm64"] }
          ]
        },
        "rpm": {
          "systems": [
            { "system": "Fedora 44", "id": "fedora", "version_id": "44", "architectures": ["x86_64"] }
          ]
        },
        "flatpak": { "architectures": ["x86_64"] }
      }
    },
    {
      "version": "2026.46.9",
      "downloads": [
        { "platform": "macOS", "architecture": "arm64", "name": "ladybird-2026.46.9-macOS-arm64.dmg", "minimum_macos_version": "14.4" },
        { "platform": "Linux", "architecture": "aarch64", "name": "ladybird-2026.46.9-Linux-aarch64.AppImage" }
      ],
      "repositories": {
        "apt": {
          "systems": [
            { "system": "Ubuntu 26.04", "id": "ubuntu", "version_id": "26.04", "suite": "resolute", "architectures": ["amd64", "arm64"] }
          ]
        },
        "rpm": {
          "systems": [
            { "system": "Fedora 44", "id": "fedora", "version_id": "44", "architectures": ["x86_64", "aarch64"] }
          ]
        },
        "flatpak": { "architectures": ["x86_64", "aarch64"] }
      }
    }
  ]
})~~~"sv;

static Optional<String> newest_for(SystemDescription const& system)
{
    return MUST(WebView::newest_release_for_system(RELEASES, system));
}

static SystemDescription linux_system(InstallMethod install_method, Architecture architecture, StringView id = {}, StringView version_id = {})
{
    SystemDescription system { .install_method = install_method, .architecture = architecture, .os_release = {}, .macos_version = {} };
    if (!id.is_empty())
        system.os_release = { .id = MUST(String::from_utf8(id)), .version_id = MUST(String::from_utf8(version_id)), .id_like = {} };
    return system;
}

TEST_CASE(versions_compare_by_their_numbers)
{
    EXPECT(WebView::is_newer_version("2026.46.10"sv, "2026.46.9"sv));
    EXPECT(WebView::is_newer_version("2026.47.0"sv, "2026.46.10"sv));
    EXPECT(WebView::is_newer_version("2027.1.0"sv, "2026.52.3"sv));
    EXPECT(!WebView::is_newer_version("2026.46.2"sv, "2026.46.2"sv));
    EXPECT(!WebView::is_newer_version("2026.46.1"sv, "2026.46.2"sv));
    EXPECT(WebView::is_newer_version("14.4.1"sv, "14.4"sv));
    EXPECT(!WebView::is_newer_version("14.4.0"sv, "14.4"sv));
}

TEST_CASE(versions_that_are_not_numbers_are_never_newer)
{
    EXPECT(!WebView::parse_version(""sv).has_value());
    EXPECT(!WebView::parse_version("2026..1"sv).has_value());
    EXPECT(!WebView::parse_version("2026.46.1-beta"sv).has_value());
    EXPECT(!WebView::parse_version("+2026.46.1"sv).has_value());
    EXPECT(!WebView::is_newer_version("2026.46.2"sv, "1.0-dev"sv));
    EXPECT(!WebView::is_newer_version("next"sv, "2026.46.2"sv));
}

TEST_CASE(os_release_gives_the_id_and_version_of_the_system)
{
    auto release = WebView::parse_os_release(R"~~~(# A comment
NAME="Fedora Linux"
ID=fedora
VERSION_ID=44
PRETTY_NAME="Fedora Linux 44 (Workstation Edition)"
)~~~"sv);
    EXPECT_EQ(release.id, "fedora"sv);
    EXPECT_EQ(release.version_id, "44"sv);

    release = WebView::parse_os_release("ID='ubuntu'\nVERSION_ID=\"26.04\"\nVERSION_CODENAME=resolute\n"sv);
    EXPECT_EQ(release.id, "ubuntu"sv);
    EXPECT_EQ(release.version_id, "26.04"sv);

    release = WebView::parse_os_release("NAME=Something\n"sv);
    EXPECT(!release.id.has_value());
    EXPECT(!release.version_id.has_value());
}

TEST_CASE(the_mac_app_takes_the_newest_disk_image_that_runs_on_its_macos)
{
    SystemDescription system { .install_method = InstallMethod::MacOSApp, .architecture = Architecture::AArch64, .os_release = {}, .macos_version = "15.1"_string };
    EXPECT_EQ(newest_for(system), "2026.46.10"sv);

    system.macos_version = "14.6.1"_string;
    EXPECT_EQ(newest_for(system), "2026.46.9"sv);

    system.macos_version = "14.3"_string;
    EXPECT(!newest_for(system).has_value());

    system.macos_version = "15.1"_string;
    system.architecture = Architecture::X86_64;
    EXPECT(!newest_for(system).has_value());
}

TEST_CASE(a_package_names_its_format)
{
    EXPECT(WebView::parse_package_format("DEB\n"sv) == InstallMethod::DEB);
    EXPECT(WebView::parse_package_format("RPM"sv) == InstallMethod::RPM);
    EXPECT(WebView::parse_package_format("AppImage\n"sv) == InstallMethod::AppImage);
    EXPECT(!WebView::parse_package_format("Flatpak\n"sv).has_value());
    EXPECT(!WebView::parse_package_format(""sv).has_value());
}

TEST_CASE(packages_match_the_distribution_and_its_version)
{
    EXPECT_EQ(newest_for(linux_system(InstallMethod::DEB, Architecture::X86_64, "ubuntu"sv, "26.04"sv)), "2026.46.10"sv);
    EXPECT_EQ(newest_for(linux_system(InstallMethod::DEB, Architecture::X86_64, "ubuntu"sv, "26.10"sv)), "2026.47.0"sv);
    EXPECT(!newest_for(linux_system(InstallMethod::DEB, Architecture::AArch64, "ubuntu"sv, "26.10"sv)).has_value());
    EXPECT(!newest_for(linux_system(InstallMethod::DEB, Architecture::X86_64, "debian"sv, "26.04"sv)).has_value());
    EXPECT(!newest_for(linux_system(InstallMethod::DEB, Architecture::X86_64)).has_value());

    EXPECT_EQ(newest_for(linux_system(InstallMethod::RPM, Architecture::X86_64, "fedora"sv, "44"sv)), "2026.46.10"sv);
    EXPECT_EQ(newest_for(linux_system(InstallMethod::RPM, Architecture::AArch64, "fedora"sv, "44"sv)), "2026.46.9"sv);
    EXPECT(!newest_for(linux_system(InstallMethod::RPM, Architecture::X86_64, "fedora"sv, "45"sv)).has_value());
}

TEST_CASE(flatpaks_and_builds_from_source_ignore_the_distribution)
{
    EXPECT_EQ(newest_for(linux_system(InstallMethod::Flatpak, Architecture::X86_64)), "2026.46.10"sv);
    EXPECT_EQ(newest_for(linux_system(InstallMethod::Flatpak, Architecture::AArch64)), "2026.46.9"sv);
    EXPECT_EQ(newest_for(linux_system(InstallMethod::Source, Architecture::Other)), "2026.47.0"sv);
}

TEST_CASE(an_appimage_takes_the_newest_appimage_of_its_architecture)
{
    EXPECT_EQ(newest_for(linux_system(InstallMethod::AppImage, Architecture::X86_64)), "2026.46.10"sv);
    EXPECT_EQ(newest_for(linux_system(InstallMethod::AppImage, Architecture::AArch64)), "2026.46.9"sv);
    EXPECT(!newest_for(linux_system(InstallMethod::AppImage, Architecture::Other)).has_value());
}

TEST_CASE(a_release_counts_once_it_was_published_before_the_given_time)
{
    auto system = linux_system(InstallMethod::DEB, Architecture::X86_64, "ubuntu"sv, "26.04"sv);
    auto newest_before = [&](i32 year, u8 month, u8 day) {
        return MUST(WebView::newest_release_for_system(RELEASES, system, UnixDateTime::from_unix_time_parts(year, month, day, 0, 0, 0, 0)));
    };
    EXPECT_EQ(newest_before(2026, 12, 1), "2026.46.10"sv);
    EXPECT(!newest_before(2026, 11, 1).has_value());

    system = linux_system(InstallMethod::Source, Architecture::Other);
    EXPECT_EQ(newest_before(2026, 12, 1), "2026.47.0"sv);
    EXPECT_EQ(newest_before(2026, 11, 15), "2026.46.10"sv);
}

TEST_CASE(a_feed_without_releases_is_an_error)
{
    SystemDescription system;
    EXPECT(WebView::newest_release_for_system("not json"sv, system).is_error());
    EXPECT(WebView::newest_release_for_system("[]"sv, system).is_error());
    EXPECT(WebView::newest_release_for_system(R"({"format": 1})"sv, system).is_error());
    EXPECT(!MUST(WebView::newest_release_for_system(R"({"releases": []})"sv, system)).has_value());
}

TEST_CASE(a_check_is_due_once_the_interval_has_passed)
{
    auto interval = AK::Duration::from_seconds(4 * 60 * 60);
    auto now = UnixDateTime::from_seconds_since_epoch(1'800'000'000);

    EXPECT_EQ(WebView::time_until_next_update_check(UnixDateTime::epoch(), now, interval), AK::Duration::zero());
    EXPECT_EQ(WebView::time_until_next_update_check(now - AK::Duration::from_seconds(60 * 60), now, interval), AK::Duration::from_seconds(3 * 60 * 60));
    EXPECT_EQ(WebView::time_until_next_update_check(now - interval, now, interval), AK::Duration::zero());

    // A last check in the future means that the clock was turned back since.
    EXPECT_EQ(WebView::time_until_next_update_check(now + AK::Duration::from_seconds(60), now, interval), AK::Duration::zero());
}

TEST_CASE(the_release_page_is_the_tag_on_the_forge)
{
    EXPECT_EQ(WebView::release_page_url("2026.46.2"sv), "https://git.dumango.com/msdong/Dumango_Browser/releases/tag/2026.46.2"sv);
}

TEST_CASE(a_package_comes_from_the_releases_on_git_dumango_com_or_on_codeberg)
{
    static constexpr auto feed = R"~~~({
  "releases": [
    {
      "version": "2026.48.171",
      "published": "2026-12-04T12:00:00Z",
      "downloads": [
        { "platform": "Linux", "format": "rpm", "architecture": "x86_64", "systems": [{ "id": "fedora", "version_id": "45" }],
          "name": "dumango-browser-2026.48.171-1.fc45.x86_64.rpm",
          "url": "https://git.dumango.com/msdong/Dumango_Browser/releases/download/2026.48.171/dumango-browser-2026.48.171-1.fc45.x86_64.rpm",
          "size": 1234, "sha256": "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f" },
        { "platform": "Linux", "format": "rpm", "architecture": "x86_64", "systems": [{ "id": "fedora", "version_id": "45" }],
          "name": "dumango-browser-2026.48.171-1.fc45.x86_64.rpm",
          "url": "https://codeberg.org/msdong/Dumango_Browser/releases/download/2026.48.171/dumango-browser-2026.48.171-1.fc45.x86_64.rpm",
          "size": 1234, "sha256": "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f" }
      ],
      "repositories": {}
    }
  ]
})~~~"sv;
    auto fedora_45 = linux_system(InstallMethod::RPM, Architecture::X86_64, "fedora"sv, "45"sv);
    auto package = MUST(WebView::update_package_for_system(feed, "2026.48.171"sv, fedora_45));
    EXPECT(package.has_value());
    EXPECT_EQ(package->url, "https://git.dumango.com/msdong/Dumango_Browser/releases/download/2026.48.171/dumango-browser-2026.48.171-1.fc45.x86_64.rpm"sv);
}

TEST_CASE(a_package_comes_from_git_dumango_com_then_github_then_codeberg)
{
    WebView::UpdatePackage package { .version = "2026.48.204"_string, .url = "https://git.dumango.com/msdong/Dumango_Browser/releases/download/2026.48.204/dumango-browser-2026.48.204-1.fc45.x86_64.rpm"_string, .file_name = "dumango-browser-2026.48.204-1.fc45.x86_64.rpm"_string, .size = 1, .sha256 = {} };
    auto urls = WebView::update_package_urls(package);
    EXPECT_EQ(urls.size(), 3u);
    EXPECT_EQ(urls[0], package.url);
    EXPECT_EQ(urls[1], "https://github.com/msdong/Dumango-Browser/releases/download/2026.48.204/dumango-browser-2026.48.204-1.fc45.x86_64.rpm"sv);
    EXPECT_EQ(urls[2], "https://codeberg.org/msdong/Dumango_Browser/releases/download/2026.48.204/dumango-browser-2026.48.204-1.fc45.x86_64.rpm"sv);
}

TEST_CASE(a_debian_package_on_github_has_a_dot_for_the_tilde)
{
    WebView::UpdatePackage package { .version = "2026.48.204"_string, .url = "https://git.dumango.com/msdong/Dumango_Browser/releases/download/2026.48.204/dumango-browser_2026.48.204-1~ubuntu26.04_amd64.deb"_string, .file_name = "dumango-browser_2026.48.204-1~ubuntu26.04_amd64.deb"_string, .size = 1, .sha256 = {} };
    auto urls = WebView::update_package_urls(package);
    EXPECT_EQ(urls[1], "https://github.com/msdong/Dumango-Browser/releases/download/2026.48.204/dumango-browser_2026.48.204-1.ubuntu26.04_amd64.deb"sv);
    EXPECT_EQ(urls[2], "https://codeberg.org/msdong/Dumango_Browser/releases/download/2026.48.204/dumango-browser_2026.48.204-1~ubuntu26.04_amd64.deb"sv);
}

TEST_CASE(the_feed_comes_from_git_dumango_com_then_github_then_codeberg)
{
    auto const& sources = WebView::RELEASE_FEED_SOURCES;
    EXPECT(sources[0].feed.starts_with("https://git.dumango.com/"sv));
    EXPECT(sources[1].feed.starts_with("https://git.dumango.com/"sv));
    EXPECT_EQ(sources[2].feed, "https://raw.githubusercontent.com/msdong/Dumango-Browser/master/Meta/releases.json"sv);
    EXPECT_EQ(sources[2].signature, "https://raw.githubusercontent.com/msdong/Dumango-Browser/master/Meta/releases.json.sig"sv);
    EXPECT(sources[3].feed.starts_with("https://codeberg.org/"sv));
    EXPECT(sources[4].feed.starts_with("https://codeberg.org/"sv));
}

TEST_CASE(only_a_signed_current_feed_that_does_not_go_back_counts)
{
    auto now = UnixDateTime::from_seconds_since_epoch(1'800'000'000);
    auto valid = R"({"serial":5,"expires":"2099-01-01T00:00:00Z","releases":[]})"sv;
    auto valid_signature = "CZltudYqlVRYXbVjuvBQQf0dxTbrRKZMiFHXhaPMP4kZX8M3jzGjEw4aD1M8RZzWHe5PnNHVqEq5vNI+XbEXCg=="sv;
    EXPECT_EQ(MUST(WebView::verify_release_feed(valid.bytes(), valid_signature, now, {})), 5u);
    EXPECT_EQ(MUST(WebView::verify_release_feed(valid.bytes(), valid_signature, now, 5)), 5u);

    // A changed feed, a feed older than the last one seen, and an expired feed do not count.
    auto changed = R"({"serial":5,"expires":"2099-01-01T00:00:00Z","releases":[{}]})"sv;
    EXPECT(WebView::verify_release_feed(changed.bytes(), valid_signature, now, {}).is_error());
    EXPECT(WebView::verify_release_feed(valid.bytes(), valid_signature, now, 6).is_error());
    auto expired = R"({"serial":5,"expires":"2020-01-01T00:00:00Z","releases":[]})"sv;
    EXPECT(WebView::verify_release_feed(expired.bytes(), "f/4KJcIcpsed2ayamYiKeOGceyJDT3BcfP7QYnp58tIP0XpZHw+683Rq/6dxdECNUQcwuTELdoXJPHkQjbuHCg=="sv, now, {}).is_error());
    EXPECT(WebView::verify_release_feed(valid.bytes(), "bm90IGEgc2lnbmF0dXJl"sv, now, {}).is_error());
}

static constexpr auto RELEASES_WITH_PACKAGE = R"~~~({
  "releases": [
    {
      "version": "2026.48.131",
      "published": "2026-12-01T12:00:00Z",
      "downloads": [
        { "platform": "Linux", "format": "rpm", "architecture": "x86_64", "systems": [{ "id": "fedora", "version_id": "45" }],
          "name": "dumango-browser-2026.48.131-1.fc45.x86_64.rpm",
          "url": "https://git.dumango.com/msdong/Dumango_Browser/releases/download/2026.48.131/dumango-browser-2026.48.131-1.fc45.x86_64.rpm",
          "size": 1234, "sha256": "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f" }
      ],
      "repositories": {}
    },
    {
      "version": "2026.48.132",
      "published": "2026-12-02T12:00:00Z",
      "downloads": [
        { "platform": "Linux", "format": "rpm", "architecture": "x86_64", "systems": [{ "id": "fedora", "version_id": "45" }],
          "name": "dumango-browser-2026.48.132-1.fc45.x86_64.rpm",
          "url": "https://example.com/dumango-browser-2026.48.132-1.fc45.x86_64.rpm",
          "size": 1234, "sha256": "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f" }
      ],
      "repositories": {}
    }
  ]
})~~~"sv;

TEST_CASE(an_rpm_installs_the_package_of_its_distribution_from_the_repository_releases)
{
    auto fedora_45 = linux_system(InstallMethod::RPM, Architecture::X86_64, "fedora"sv, "45"sv);
    // A package from anywhere but the repository's own releases does not count, even in a signed feed.
    EXPECT_EQ(MUST(WebView::newest_release_for_system(RELEASES_WITH_PACKAGE, fedora_45)), "2026.48.131"sv);
    auto package = MUST(WebView::update_package_for_system(RELEASES_WITH_PACKAGE, "2026.48.131"sv, fedora_45));
    EXPECT(package.has_value());
    EXPECT_EQ(package->size, 1234u);
    EXPECT_EQ(package->sha256.size(), 32u);
    EXPECT_EQ(package->file_name, "dumango-browser-2026.48.131-1.fc45.x86_64.rpm"sv);
    EXPECT(!MUST(WebView::update_package_for_system(RELEASES_WITH_PACKAGE, "2026.48.132"sv, fedora_45)).has_value());

    EXPECT(!MUST(WebView::newest_release_for_system(RELEASES_WITH_PACKAGE, linux_system(InstallMethod::RPM, Architecture::X86_64, "fedora"sv, "44"sv))).has_value());
    EXPECT(!MUST(WebView::newest_release_for_system(RELEASES_WITH_PACKAGE, linux_system(InstallMethod::DEB, Architecture::X86_64, "fedora"sv, "45"sv))).has_value());
}

TEST_CASE(a_debian_package_installs_on_the_releases_it_was_built_for_and_later_ones)
{
    static constexpr auto feed = R"~~~({
  "releases": [
    {
      "version": "2026.48.140",
      "published": "2026-12-01T12:00:00Z",
      "downloads": [
        { "platform": "Linux", "format": "deb", "architecture": "amd64", "systems": [{ "id": "ubuntu", "min_version_id": "26.04" }, { "id": "linuxmint", "min_version_id": "23" }, { "id": "debian", "min_version_id": "14" }],
          "name": "dumango-browser_2026.48.140_amd64.deb",
          "url": "https://git.dumango.com/msdong/Dumango_Browser/releases/download/2026.48.140/dumango-browser_2026.48.140_amd64.deb",
          "size": 99, "sha256": "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f" }
      ],
      "repositories": {}
    }
  ]
})~~~"sv;
    auto package_for = [&](StringView id, StringView version_id) {
        return MUST(WebView::update_package_for_system(feed, "2026.48.140"sv, linux_system(InstallMethod::DEB, Architecture::X86_64, id, version_id))).has_value();
    };
    EXPECT_EQ(MUST(WebView::newest_release_for_system(feed, linux_system(InstallMethod::DEB, Architecture::X86_64, "linuxmint"sv, "23"sv))), "2026.48.140"sv);
    EXPECT(package_for("ubuntu"sv, "26.04"sv));
    EXPECT(package_for("ubuntu"sv, "26.10"sv));
    EXPECT(package_for("linuxmint"sv, "23.1"sv));
    // Older releases than the one it was built on would lack its libraries.
    EXPECT(!package_for("ubuntu"sv, "24.04"sv));
    EXPECT(!package_for("linuxmint"sv, "22.1"sv));
    EXPECT(!package_for("debian"sv, "13"sv));
    EXPECT(!MUST(WebView::update_package_for_system(feed, "2026.48.140"sv, linux_system(InstallMethod::DEB, Architecture::AArch64, "debian"sv, "13"sv))).has_value());
    EXPECT(!MUST(WebView::update_package_for_system(feed, "2026.48.140"sv, linux_system(InstallMethod::RPM, Architecture::X86_64, "fedora"sv, "45"sv))).has_value());
}

TEST_CASE(os_release_names_the_distributions_it_is_like)
{
    auto release = WebView::parse_os_release("ID=linuxmint\nID_LIKE=\"ubuntu debian\"\nVERSION_ID=\"22.1\"\n"sv);
    EXPECT_EQ(release.id_like.size(), 2u);
    EXPECT_EQ(release.id_like[1], "debian"sv);
}

TEST_CASE(windows_takes_the_installer_and_linux_its_own_package)
{
    static constexpr auto feed = R"~~~({
  "releases": [
    {
      "version": "2026.48.174",
      "published": "2026-12-05T12:00:00Z",
      "downloads": [
        { "platform": "Linux", "format": "rpm", "architecture": "x86_64", "systems": [{ "id": "fedora", "version_id": "45" }],
          "name": "dumango-browser-2026.48.174-1.fc45.x86_64.rpm",
          "url": "https://git.dumango.com/msdong/Dumango_Browser/releases/download/2026.48.174/dumango-browser-2026.48.174-1.fc45.x86_64.rpm",
          "size": 1234, "sha256": "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f" },
        { "platform": "Windows", "format": "exe", "architecture": "x86_64",
          "name": "dumango-browser-2026.48.174-win64.exe",
          "url": "https://git.dumango.com/msdong/Dumango_Browser/releases/download/2026.48.174/dumango-browser-2026.48.174-win64.exe",
          "size": 5678, "sha256": "1f1e1d1c1b1a191817161514131211100f0e0d0c0b0a09080706050403020100" },
        { "platform": "Windows", "format": "exe", "architecture": "x86_64",
          "name": "dumango-browser-2026.48.174-win64.exe",
          "url": "https://example.com/dumango-browser-2026.48.174-win64.exe",
          "size": 5678, "sha256": "1f1e1d1c1b1a191817161514131211100f0e0d0c0b0a09080706050403020100" }
      ],
      "repositories": {}
    }
  ]
})~~~"sv;
    SystemDescription windows { .install_method = InstallMethod::WindowsInstaller, .architecture = Architecture::X86_64, .os_release = {}, .macos_version = {} };
    EXPECT_EQ(MUST(WebView::newest_release_for_system(feed, windows)), "2026.48.174"sv);
    auto installer = MUST(WebView::update_package_for_system(feed, "2026.48.174"sv, windows));
    EXPECT(installer.has_value());
    EXPECT_EQ(installer->file_name, "dumango-browser-2026.48.174-win64.exe"sv);
    EXPECT_EQ(installer->size, 5678u);

    auto fedora_45 = linux_system(InstallMethod::RPM, Architecture::X86_64, "fedora"sv, "45"sv);
    auto rpm = MUST(WebView::update_package_for_system(feed, "2026.48.174"sv, fedora_45));
    EXPECT(rpm.has_value());
    EXPECT_EQ(rpm->file_name, "dumango-browser-2026.48.174-1.fc45.x86_64.rpm"sv);

    // An installer for another architecture, and a Linux system without packages of its own, get nothing.
    windows.architecture = Architecture::AArch64;
    EXPECT(!MUST(WebView::newest_release_for_system(feed, windows)).has_value());
    EXPECT(!MUST(WebView::newest_release_for_system(feed, linux_system(InstallMethod::DEB, Architecture::X86_64, "ubuntu"sv, "26.04"sv))).has_value());
    EXPECT(WebView::parse_package_format("NSIS\n"sv) == InstallMethod::WindowsInstaller);
}
