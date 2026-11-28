/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonValue.h>
#include <AK/LexicalPath.h>
#include <LibCore/File.h>
#include <LibCore/StandardPaths.h>
#include <LibCore/System.h>
#include <LibWebView/PasskeyStore.h>
#include <LibWebView/Settings.h>

// The files of a profile may be damaged or written by an older version. Opening one must never crash the browser:
// the settings, and the passkeys with their keys, are read from whatever the file holds.
extern "C" int LLVMFuzzerTestOneInput(uint8_t const* data, size_t size)
{
    AK::set_debug_enabled(false);
    auto input = StringView { data, size };

    if (auto json = JsonValue::from_string(input); !json.is_error() && json.value().is_object())
        (void)WebView::Settings::create_from_json(json.value());

    static auto const directory = [] {
        auto path = LexicalPath::join(Core::StandardPaths::tempfile_directory(), ByteString::formatted("fuzz-profile-stores-{}", Core::System::getpid())).string();
        (void)Core::System::mkdir(path, 0700);
        return path;
    }();
    if (auto file = Core::File::open(LexicalPath::join(directory, "Passkeys.json"sv).string(), Core::File::OpenMode::Write | Core::File::OpenMode::Truncate); !file.is_error())
        (void)file.value()->write_until_depleted(ReadonlyBytes { data, size });
    (void)WebView::PasskeyStore::create(directory);
    return 0;
}
