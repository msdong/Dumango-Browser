/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonObject.h>
#include <AK/JsonValue.h>
#include <AK/LexicalPath.h>
#include <AK/QuickSort.h>
#include <AK/StringBuilder.h>
#include <LibCore/DirIterator.h>
#include <LibCore/File.h>
#include <LibCore/System.h>
#include <LibFileSystem/FileSystem.h>
#include <LibWebView/Process.h>
#include <LibWebView/ProfileManager.h>

#if defined(AK_OS_WINDOWS)
#    include <AK/Windows.h>
#else
#    include <errno.h>
#    include <signal.h>
#    include <sys/file.h>
#endif

namespace WebView {

static constexpr auto default_color = "#2f6fd6"sv;

ProfileManager::ProfileManager(ProfileRoots roots, ByteString current_id)
    : m_roots(move(roots))
    , m_current_id(move(current_id))
{
}

ByteString ProfileManager::folder(ByteString const& root, StringView id) const
{
    return LexicalPath::join(root, "Ladybird"sv, "Profiles"sv, id).string();
}

ByteString ProfileManager::metadata_path() const
{
    return LexicalPath::join(m_roots.config, "Ladybird"sv, "Profiles.json"sv).string();
}

ErrorOr<JsonObject> ProfileManager::load_metadata() const
{
    auto file = Core::File::open(metadata_path(), Core::File::OpenMode::Read);
    if (file.is_error())
        return JsonObject {};
    auto contents = TRY(file.value()->read_until_eof());
    auto json = JsonValue::from_string(contents);
    if (json.is_error() || !json.value().is_object())
        return JsonObject {};
    return json.release_value().as_object();
}

ErrorOr<void> ProfileManager::save_metadata(JsonObject const& metadata) const
{
    // NB: Written to a file beside it and moved over it, so a crash leaves the old names, never half a file.
    auto path = metadata_path();
    auto temporary = ByteString::formatted("{}.new", path);
    {
        auto file = TRY(Core::File::open(temporary, Core::File::OpenMode::Write | Core::File::OpenMode::Truncate));
        auto serialized = metadata.serialized();
        TRY(file->write_until_depleted(serialized.bytes()));
    }
    TRY(FileSystem::move_file(path, temporary, FileSystem::PreserveMode::Nothing));
    return {};
}

static u64 size_of_folder(ByteString const& path)
{
    u64 size = 0;
    Core::DirIterator iterator(path, Core::DirIterator::SkipDots);
    while (iterator.has_next()) {
        auto entry = iterator.next_full_path();
        auto stat = Core::System::lstat(entry);
        if (stat.is_error())
            continue;
        if (S_ISDIR(stat.value().st_mode))
            size += size_of_folder(entry);
        else if (S_ISREG(stat.value().st_mode))
            size += stat.value().st_size;
    }
    return size;
}

bool ProfileManager::is_running(StringView id) const
{
    auto paths = Process::paths_for_process("Ladybird"sv, folder(m_roots.runtime, id));
    if (paths.is_error())
        return false;
    auto file = Core::File::open(paths.value().pid_path, Core::File::OpenMode::Read);
    if (file.is_error())
        return false;
    auto contents = file.value()->read_until_eof();
    if (contents.is_error())
        return false;
    auto pid = StringView { contents.value() }.trim_whitespace().split_view(' ').first().to_number<pid_t>();
    if (!pid.has_value() || *pid <= 0)
        return false;
#if defined(AK_OS_WINDOWS)
    auto process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(*pid));
    if (!process)
        return false;
    DWORD exit_code = 0;
    auto alive = GetExitCodeProcess(process, &exit_code) && exit_code == STILL_ACTIVE;
    CloseHandle(process);
    return alive;
#else
    return kill(*pid, 0) == 0 || errno == EPERM;
#endif
}

bool ProfileManager::is_valid_color(StringView color)
{
    if (color.length() != 7 || color[0] != '#')
        return false;
    for (auto character : color.substring_view(1))
        if (!is_ascii_hex_digit(character))
            return false;
    return true;
}

Vector<ProfileManager::Entry> ProfileManager::profiles() const
{
    auto metadata = load_metadata().release_value_but_fixme_should_propagate_errors();

    Vector<ByteString> ids;
    Core::DirIterator iterator(LexicalPath::join(m_roots.config, "Ladybird"sv, "Profiles"sv).string(), Core::DirIterator::SkipDots);
    while (iterator.has_next()) {
        auto name = iterator.next_path();
        if (Profile::is_valid_name(name) && FileSystem::is_directory(folder(m_roots.config, name)))
            ids.append(name);
    }
    metadata.for_each_member([&](auto const& id, auto const&) {
        auto id_string = id.to_byte_string();
        if (Profile::is_valid_name(id_string) && !ids.contains_slow(id_string))
            ids.append(id_string);
    });

    Vector<Entry> entries;
    for (auto const& id : ids) {
        Entry entry;
        entry.id = id;
        entry.is_default = id == DEFAULT_PROFILE_NAME;
        entry.is_banking = id == BANKING_PROFILE_NAME;
        entry.is_current = id == m_current_id;
        entry.is_running = entry.is_current || is_running(id);
        entry.name = MUST(String::from_byte_string(id));
        if (entry.is_default)
            entry.name = "Standard"_string;
        else if (entry.is_banking)
            entry.name = "Banking"_string;
        entry.color = MUST(String::from_utf8(entry.is_banking ? "#1f8f4e"sv : default_color));
        if (auto info = metadata.get_object(MUST(String::from_byte_string(id))); info.has_value()) {
            if (auto name = info->get_string("name"sv); name.has_value() && !name->is_empty())
                entry.name = *name;
            if (auto color = info->get_string("color"sv); color.has_value() && is_valid_color(*color))
                entry.color = *color;
        }
        entry.size = size_of_folder(folder(m_roots.config, id)) + size_of_folder(folder(m_roots.data, id));
        entries.append(move(entry));
    }

    // The default profile first, then by name.
    quick_sort(entries, [](auto const& a, auto const& b) {
        if (a.is_default != b.is_default)
            return a.is_default;
        return a.name.bytes_as_string_view() < b.name.bytes_as_string_view();
    });
    return entries;
}

static ByteString identifier_for(StringView name)
{
    StringBuilder builder;
    for (auto code_point : Utf8View { name }) {
        if (is_ascii_alphanumeric(code_point))
            builder.append(to_ascii_lowercase(static_cast<char>(code_point)));
        else if (code_point == U'ä')
            builder.append("ae"sv);
        else if (code_point == U'ö')
            builder.append("oe"sv);
        else if (code_point == U'ü')
            builder.append("ue"sv);
        else if (code_point == U'ß')
            builder.append("ss"sv);
        else if (!builder.is_empty() && !builder.string_view().ends_with('-'))
            builder.append('-');
    }
    auto identifier = builder.to_byte_string();
    while (identifier.ends_with('-'))
        identifier = identifier.substring(0, identifier.length() - 1);
    return identifier.is_empty() ? ByteString("profil") : identifier;
}

ErrorOr<ByteString> ProfileManager::create(StringView name, StringView color)
{
    auto trimmed = name.trim_whitespace();
    if (trimmed.is_empty() || trimmed.length() > 64)
        return Error::from_string_literal("A profile needs a name of at most 64 characters");
    if (!is_valid_color(color))
        return Error::from_string_literal("Invalid color");

    auto existing = profiles();
    auto base = identifier_for(trimmed);
    auto id = base;
    for (size_t suffix = 2; id == DEFAULT_PROFILE_NAME || id == BANKING_PROFILE_NAME || id == "developer"sv || any_of(existing, [&](auto const& entry) { return entry.id == id; }); ++suffix)
        id = ByteString::formatted("{}-{}", base, suffix);

    auto metadata = TRY(load_metadata());
    JsonObject info;
    info.set("name"sv, MUST(String::from_utf8(trimmed)));
    info.set("color"sv, MUST(String::from_utf8(color)));
    metadata.set(MUST(String::from_byte_string(id)), move(info));
    TRY(save_metadata(metadata));
    return id;
}

ErrorOr<void> ProfileManager::edit(StringView id, StringView name, StringView color)
{
    auto trimmed = name.trim_whitespace();
    if (!Profile::is_valid_name(id) || trimmed.is_empty() || trimmed.length() > 64 || !is_valid_color(color))
        return Error::from_string_literal("Invalid profile name or color");
    auto metadata = TRY(load_metadata());
    JsonObject info;
    info.set("name"sv, MUST(String::from_utf8(trimmed)));
    info.set("color"sv, MUST(String::from_utf8(color)));
    metadata.set(MUST(String::from_utf8(id)), move(info));
    TRY(save_metadata(metadata));
    return {};
}

ErrorOr<Vector<ByteString>> ProfileManager::folders_to_delete(StringView id)
{
    if (!Profile::is_valid_name(id) || id == DEFAULT_PROFILE_NAME || id == BANKING_PROFILE_NAME || id == m_current_id)
        return Error::from_string_literal("This profile cannot be deleted");
    if (is_running(id))
        return Error::from_string_literal("The profile is open in a window");

#if !defined(AK_OS_WINDOWS)
    // NB: A browser starting on the profile holds its startup lock, so a profile whose lock is taken is not deleted.
    if (auto lock = Core::File::open(LexicalPath::join(folder(m_roots.runtime, id), "startup.lock"sv).string(), Core::File::OpenMode::Read); !lock.is_error()) {
        if (flock(lock.value()->fd(), LOCK_EX | LOCK_NB) < 0)
            return Error::from_string_literal("The profile is being opened");
        flock(lock.value()->fd(), LOCK_UN);
    }
#endif

    // Only real folders go, never what a link in their place points to.
    Vector<ByteString> folders;
    for (auto const* root : { &m_roots.config, &m_roots.data, &m_roots.cache }) {
        auto path = folder(*root, id);
        auto stat = Core::System::lstat(path);
        if (stat.is_error())
            continue;
        if (!S_ISDIR(stat.value().st_mode))
            return Error::from_string_literal("A folder of the profile is a link");
        folders.append(move(path));
    }
    return folders;
}

void ProfileManager::forget(StringView id)
{
    auto metadata = load_metadata();
    if (metadata.is_error())
        return;
    if (metadata.value().remove(id))
        (void)save_metadata(metadata.value());
}

}
