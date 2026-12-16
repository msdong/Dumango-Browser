/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/StringBuilder.h>
#include <AK/Vector.h>
#include <LibWeb/WebRTC/LocalDescriptionCandidates.h>

namespace Web::WebRTC {

namespace {

struct Section {
    size_t first_line { 0 };
    size_t end_line { 0 };
};

struct ParsedDescription {
    Vector<StringView> lines;
    Vector<Section> sections;
};

ParsedDescription parse(StringView sdp)
{
    ParsedDescription parsed;
    for (auto line : sdp.split_view('\n', SplitBehavior::KeepEmpty)) {
        if (line.ends_with('\r'))
            line = line.substring_view(0, line.length() - 1);
        parsed.lines.append(line);
    }
    // A description ends with a line break, which leaves one empty line at the end.
    while (!parsed.lines.is_empty() && parsed.lines.last().is_empty())
        parsed.lines.take_last();
    for (size_t i = 0; i < parsed.lines.size(); ++i) {
        if (!parsed.lines[i].starts_with("m="sv))
            continue;
        if (!parsed.sections.is_empty())
            parsed.sections.last().end_line = i;
        parsed.sections.append({ i, parsed.lines.size() });
    }
    return parsed;
}

Optional<StringView> attribute_in(ParsedDescription const& parsed, Section const& section, StringView prefix)
{
    for (size_t i = section.first_line; i < section.end_line; ++i) {
        if (parsed.lines[i].starts_with(prefix))
            return parsed.lines[i].substring_view(prefix.length()).trim_whitespace();
    }
    return {};
}

bool has_line(ParsedDescription const& parsed, Section const& section, StringView wanted)
{
    for (size_t i = section.first_line; i < section.end_line; ++i) {
        if (parsed.lines[i] == wanted)
            return true;
    }
    return false;
}

// Lines are put before a=end-of-candidates, if the section has it already, and otherwise at its end.
String serialize(ParsedDescription const& parsed, Vector<Optional<String>> const& insert_at_section_end)
{
    StringBuilder builder;
    auto append_line = [&](StringView line) {
        builder.append(line);
        builder.append("\r\n"sv);
    };
    size_t next_section = 0;
    for (size_t i = 0; i <= parsed.lines.size(); ++i) {
        while (next_section < parsed.sections.size() && parsed.sections[next_section].end_line == i) {
            if (insert_at_section_end[next_section].has_value())
                append_line(*insert_at_section_end[next_section]);
            ++next_section;
        }
        if (i < parsed.lines.size())
            append_line(parsed.lines[i]);
    }
    return builder.to_string_without_validation();
}

}

Optional<String> add_candidate_to_local_description(StringView sdp, StringView candidate, Optional<StringView> sdp_mid, Optional<u32> sdp_mline_index)
{
    candidate = candidate.trim_whitespace();
    if (candidate.starts_with("a="sv))
        candidate = candidate.substring_view(2);
    if (!candidate.starts_with("candidate:"sv) || candidate.contains('\n') || candidate.contains('\r'))
        return {};

    auto parsed = parse(sdp);
    Optional<size_t> target;
    if (sdp_mid.has_value() && !sdp_mid->is_empty()) {
        for (size_t i = 0; i < parsed.sections.size(); ++i) {
            if (attribute_in(parsed, parsed.sections[i], "a=mid:"sv) == *sdp_mid) {
                target = i;
                break;
            }
        }
    }
    if (!target.has_value() && sdp_mline_index.has_value() && *sdp_mline_index < parsed.sections.size())
        target = *sdp_mline_index;
    if (!target.has_value())
        return {};

    auto const& section = parsed.sections[*target];
    // A candidate of an earlier or later ICE generation, such as one from before an ICE restart, names another ufrag.
    auto parts = candidate.split_view(' ');
    for (size_t i = 0; i + 1 < parts.size(); ++i) {
        if (parts[i] != "ufrag"sv)
            continue;
        auto ufrag = attribute_in(parsed, section, "a=ice-ufrag:"sv);
        if (!ufrag.has_value())
            ufrag = attribute_in(parsed, Section { 0, parsed.sections.is_empty() ? parsed.lines.size() : parsed.sections.first().first_line }, "a=ice-ufrag:"sv);
        if (ufrag.has_value() && *ufrag != parts[i + 1])
            return {};
    }

    auto line = MUST(String::formatted("a={}", candidate));
    if (has_line(parsed, section, line) || has_line(parsed, section, "a=end-of-candidates"sv))
        return {};

    Vector<Optional<String>> inserts;
    inserts.resize(parsed.sections.size());
    inserts[*target] = move(line);
    return serialize(parsed, inserts);
}

Optional<String> mid_of_section(StringView sdp, u32 sdp_mline_index)
{
    auto parsed = parse(sdp);
    if (sdp_mline_index >= parsed.sections.size())
        return {};
    auto mid = attribute_in(parsed, parsed.sections[sdp_mline_index], "a=mid:"sv);
    if (!mid.has_value() || mid->is_empty())
        return {};
    return MUST(String::from_utf8(*mid));
}

Optional<String> add_end_of_candidates_to_local_description(StringView sdp)
{
    auto parsed = parse(sdp);
    Vector<Optional<String>> inserts;
    inserts.resize(parsed.sections.size());
    bool changed = false;
    for (size_t i = 0; i < parsed.sections.size(); ++i) {
        // A rejected section (port 0) gathers nothing.
        if (parsed.lines[parsed.sections[i].first_line].split_view(' ').size() > 1 && parsed.lines[parsed.sections[i].first_line].split_view(' ')[1] == "0"sv)
            continue;
        if (has_line(parsed, parsed.sections[i], "a=end-of-candidates"sv))
            continue;
        inserts[i] = "a=end-of-candidates"_string;
        changed = true;
    }
    if (!changed)
        return {};
    return serialize(parsed, inserts);
}

}
