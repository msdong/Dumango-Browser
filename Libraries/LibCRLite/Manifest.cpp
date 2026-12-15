/*
 * Copyright (c) 2026-present, the Dumango developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/CharacterTypes.h>
#include <AK/LexicalPath.h>
#include <AK/StringBuilder.h>
#include <LibCRLite/Manifest.h>
#include <LibCore/File.h>
#include <LibCore/System.h>

namespace CRLite {

static constexpr auto manifest_name = "filters.list"sv;
static constexpr auto magic = "crlite 1"sv;

ByteString filter_path(StringView directory, StringView hash)
{
    return LexicalPath::join(directory, ByteString::formatted("{}.filter", hash)).string();
}

bool is_valid_hash(StringView hash)
{
    return hash.length() == 64 && all_of(hash, [](char c) { return is_ascii_digit(c) || (c >= 'a' && c <= 'f'); });
}

ErrorOr<Manifest> read_manifest(StringView directory)
{
    auto file = TRY(Core::File::open(LexicalPath::join(directory, manifest_name).string(), Core::File::OpenMode::Read));
    auto contents = TRY(file->read_until_eof(64 * KiB));
    auto lines = StringView { contents }.split_view('\n');
    if (lines.size() < 4 || lines[0] != magic)
        return Error::from_string_literal("Not a list of CRLite filters");
    auto value_of = [](StringView line, StringView key) -> StringView {
        return line.starts_with(key) ? line.substring_view(key.length()) : StringView {};
    };
    auto newest = value_of(lines[1], "newest "sv).to_number<i64>();
    auto collection = value_of(lines[2], "collection "sv).to_number<u64>();
    if (!newest.has_value() || !collection.has_value())
        return Error::from_string_literal("The list of CRLite filters is damaged");
    Manifest manifest { UnixDateTime::from_milliseconds_since_epoch(*newest), *collection, {} };
    for (auto line : lines.span().slice(3)) {
        if (!is_valid_hash(line))
            return Error::from_string_literal("The list of CRLite filters names an invalid file");
        manifest.hashes.append(line);
    }
    return manifest;
}

ErrorOr<void> write_manifest(StringView directory, Manifest const& manifest)
{
    StringBuilder builder;
    builder.appendff("{}\nnewest {}\ncollection {}\n", magic, manifest.newest.milliseconds_since_epoch(), manifest.collection_timestamp);
    for (auto const& hash : manifest.hashes) {
        VERIFY(is_valid_hash(hash));
        builder.appendff("{}\n", hash);
    }
    auto path = LexicalPath::join(directory, manifest_name).string();
    auto temporary_path = ByteString::formatted("{}.new", path);
    {
        auto file = TRY(Core::File::open(temporary_path, Core::File::OpenMode::Write | Core::File::OpenMode::Truncate, 0600));
        TRY(file->write_until_depleted(builder.string_view().bytes()));
    }
    // NB: A network service may start at any time, so it only ever reads a whole list.
    TRY(Core::System::rename(temporary_path, path));
    return {};
}

}
