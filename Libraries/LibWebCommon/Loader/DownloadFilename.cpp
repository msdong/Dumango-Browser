/*
 * Copyright (c) 2026, Tim Ledbetter <tim.ledbetter@ladybird.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/AllOf.h>
#include <AK/LexicalPath.h>
#include <AK/StringBuilder.h>
#include <AK/Utf8View.h>
#include <LibWebCommon/Loader/DownloadFilename.h>

namespace Web {

ByteString truncate_filename_to_byte_length(ByteString filename, size_t maximum_byte_length)
{
    if (filename.length() <= maximum_byte_length)
        return filename;

    auto is_utf8_continuation_byte = [](char byte) {
        return (static_cast<u8>(byte) & 0b1100'0000) == 0b1000'0000;
    };

    // Avoid truncating in the middle of a multi-byte UTF-8 sequence.
    auto length = maximum_byte_length;
    for (size_t i = 0; i < 3; ++i) {
        if (length == 0 || !is_utf8_continuation_byte(filename[length]))
            break;
        --length;
    }
    return filename.substring(0, length);
}

// Characters that change how the rest of a name reads, or that cannot be seen at all: the bidirectional controls let
// "rechnung<RLO>fdp.exe" look like "rechnungexe.pdf", and invisible ones hide what a name really says.
static bool is_invisible_or_reordering(u32 code_point)
{
    return code_point < 0x20 || code_point == 0x7F
        || (code_point >= 0x80 && code_point <= 0x9F)
        || code_point == 0x061C || code_point == 0x180E
        || code_point == 0x200B || code_point == 0x200E || code_point == 0x200F
        || (code_point >= 0x202A && code_point <= 0x202E)
        || (code_point >= 0x2060 && code_point <= 0x2064)
        || (code_point >= 0x2066 && code_point <= 0x2069)
        || code_point == 0xFEFF
        || (code_point >= 0xFFF9 && code_point <= 0xFFFB);
}

// Characters Windows does not allow in a file name; ":" would even write into a hidden stream of another file. They are
// replaced everywhere, so that a file keeps its name when it is copied to a Windows system or a USB stick.
static bool is_forbidden_in_file_names(u32 code_point)
{
    return code_point == '/' || code_point == '\\' || code_point == ':' || code_point == '*' || code_point == '?'
        || code_point == '"' || code_point == '<' || code_point == '>' || code_point == '|';
}

// https://learn.microsoft.com/en-us/windows/win32/fileio/naming-a-file#naming-conventions
// A name of a device opens the device on Windows, whatever extension follows it.
static bool is_windows_device_name(StringView name)
{
    auto stem = name;
    if (auto dot = name.find('.'); dot.has_value())
        stem = name.substring_view(0, *dot);
    stem = stem.trim(" "sv, TrimMode::Right);
    for (auto device : { "CON"sv, "PRN"sv, "AUX"sv, "NUL"sv, "CONIN$"sv, "CONOUT$"sv }) {
        if (stem.equals_ignoring_ascii_case(device))
            return true;
    }
    if (stem.length() == 4 && (stem.starts_with("COM"sv, CaseSensitivity::CaseInsensitive) || stem.starts_with("LPT"sv, CaseSensitivity::CaseInsensitive)))
        return stem[3] >= '0' && stem[3] <= '9';
    // NB: Windows also takes the superscript digits, as in COM¹.
    if (stem.length() == 5 && (stem.starts_with("COM"sv, CaseSensitivity::CaseInsensitive) || stem.starts_with("LPT"sv, CaseSensitivity::CaseInsensitive)))
        return stem.ends_with("\xc2\xb9"sv) || stem.ends_with("\xc2\xb2"sv) || stem.ends_with("\xc2\xb3"sv);
    return false;
}

ByteString sanitize_suggested_download_filename(ByteString filename)
{
    filename = LexicalPath::basename(move(filename));

    StringBuilder builder;
    Utf8View view { filename.view() };
    for (auto it = view.begin(); it != view.end(); ++it) {
        // NB: Bytes that are no UTF-8 cannot be shown, and could be read as something else on another system.
        if (it.underlying_code_point_length_in_bytes() == 1 && static_cast<u8>(*it.underlying_code_point_bytes().data()) >= 0x80) {
            builder.append('_');
            continue;
        }
        auto code_point = *it;
        if (code_point == 0)
            builder.append('_');
        else if (is_invisible_or_reordering(code_point))
            continue;
        else if (is_forbidden_in_file_names(code_point))
            builder.append('_');
        else
            builder.append_code_point(code_point);
    }

    // NB: Windows drops dots and spaces at the end of a name, so "virus.exe." would run as "virus.exe"; spaces in front
    //     hide the name's start. A dot in front hides the file on Linux and macOS.
    auto sanitized_view = builder.string_view().trim(" ."sv, TrimMode::Right).trim(" "sv, TrimMode::Left);
    auto sanitized = sanitized_view.to_byte_string();
    if (sanitized.starts_with('.'))
        sanitized = ByteString::formatted("_{}", sanitized.substring_view(1));

    if (sanitized.is_empty() || all_of(sanitized, [](char c) { return c == '_' || c == '.'; }))
        return "download";
    if (is_windows_device_name(sanitized))
        sanitized = ByteString::formatted("_{}", sanitized);

    if (sanitized.length() > maximum_filename_byte_length) {
        // Preserve the extension when truncating, so the file type is not lost.
        auto lexical_filename = LexicalPath { sanitized };
        auto extension = lexical_filename.extension();
        if (!extension.is_empty() && extension.length() + 1 < maximum_filename_byte_length) {
            auto truncated_title = truncate_filename_to_byte_length(lexical_filename.title(), maximum_filename_byte_length - extension.length() - 1);
            return ByteString::formatted("{}.{}", truncated_title, extension);
        }
        return truncate_filename_to_byte_length(move(sanitized), maximum_filename_byte_length);
    }
    return sanitized;
}

ByteString numbered_download_filename(ByteString const& filename, u64 index)
{
    auto lexical_filename = LexicalPath { filename };
    auto title = lexical_filename.title();
    auto extension = lexical_filename.extension();
    auto number = ByteString::formatted(" ({})", index);

    // NB: The number always fits. The extension is shortened if the number leaves too little room for it, and the title
    //     takes what remains.
    auto room_for_extension_and_title = maximum_filename_byte_length - number.length();
    auto dotted_extension = extension.is_empty() ? ByteString {} : truncate_filename_to_byte_length(ByteString::formatted(".{}", extension), room_for_extension_and_title);
    auto truncated_title = truncate_filename_to_byte_length(title, room_for_extension_and_title - dotted_extension.length());
    return ByteString::formatted("{}{}{}", truncated_title, number, dotted_extension);
}

}
