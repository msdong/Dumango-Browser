/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/QuickSort.h>
#include <LibWebView/ReadingList.h>
#include <LibWebView/Utilities.h>

namespace WebView {

static constexpr u32 READING_LIST_VERSION = 1;

ReadingList ReadingList::create(ByteString path)
{
    ReadingList reading_list { move(path) };
    reading_list.load();
    return reading_list;
}

ReadingList::ReadingList(ByteString path)
    : m_path(move(path))
{
}

Optional<ReadingListEntry const&> ReadingList::find(u64 id) const
{
    for (auto const& entry : m_entries) {
        if (entry.id == id)
            return entry;
    }
    return {};
}

Optional<ReadingListEntry const&> ReadingList::find_by_url(StringView url) const
{
    for (auto const& entry : m_entries) {
        if (entry.url == url)
            return entry;
    }
    return {};
}

u64 ReadingList::add(ReadingListEntry entry)
{
    // NB: An article saved again keeps its id, so a reader view that shows it stays on it.
    auto existing = m_entries.find_first_index_if([&](auto const& candidate) { return candidate.url == entry.url; });
    if (existing.has_value()) {
        entry.id = m_entries[*existing].id;
        m_entries.remove(*existing);
    } else {
        entry.id = m_next_id++;
    }

    auto id = entry.id;
    m_entries.prepend(move(entry));
    persist();
    return id;
}

bool ReadingList::remove(u64 id)
{
    if (!m_entries.remove_first_matching([&](auto const& entry) { return entry.id == id; }))
        return false;
    persist();
    return true;
}

bool ReadingList::set_read(u64 id, bool read)
{
    for (auto& entry : m_entries) {
        if (entry.id != id)
            continue;
        if (entry.read == read)
            return true;
        entry.read = read;
        persist();
        return true;
    }
    return false;
}

void ReadingList::apply_sync(Vector<ReadingListEntry> entries, Vector<String> const& removed_urls)
{
    for (auto const& url : removed_urls)
        m_entries.remove_first_matching([&](auto const& entry) { return entry.url == url; });
    for (auto& entry : entries) {
        auto existing = m_entries.find_first_index_if([&](auto const& candidate) { return candidate.url == entry.url; });
        if (existing.has_value()) {
            entry.id = m_entries[*existing].id;
            m_entries[*existing] = move(entry);
        } else {
            entry.id = m_next_id++;
            m_entries.append(move(entry));
        }
    }
    // NB: The newest article comes first, as when it is saved here.
    quick_sort(m_entries, [](auto const& a, auto const& b) { return a.added_at > b.added_at; });
    persist();
}

JsonValue ReadingList::serialize_entry(ReadingListEntry const& entry, bool with_content) const
{
    JsonObject object;
    object.set("id"sv, entry.id);
    object.set("url"sv, entry.url);
    object.set("title"sv, entry.title);
    object.set("byline"sv, entry.byline.has_value() ? JsonValue { *entry.byline } : JsonValue {});
    object.set("siteName"sv, entry.site_name.has_value() ? JsonValue { *entry.site_name } : JsonValue {});
    object.set("wordCount"sv, entry.word_count);
    object.set("addedAt"sv, entry.added_at.milliseconds_since_epoch());
    object.set("read"sv, entry.read);
    if (with_content)
        object.set("content"sv, entry.content_html);
    return object;
}

void ReadingList::load()
{
    if (m_path.is_empty())
        return;

    auto json = read_json_file(m_path);
    if (json.is_error())
        return;

    auto entries = json.value().get_array("entries"sv);
    if (!entries.has_value())
        return;

    entries->for_each([&](JsonValue const& value) {
        if (!value.is_object())
            return;
        auto const& object = value.as_object();

        auto id = object.get_u64("id"sv);
        auto url = object.get_string("url"sv);
        auto title = object.get_string("title"sv);
        auto content = object.get_string("content"sv);
        if (!id.has_value() || !url.has_value() || !title.has_value() || !content.has_value())
            return;

        ReadingListEntry entry;
        entry.id = *id;
        entry.url = *url;
        entry.title = *title;
        if (auto byline = object.get_string("byline"sv); byline.has_value())
            entry.byline = *byline;
        if (auto site_name = object.get_string("siteName"sv); site_name.has_value())
            entry.site_name = *site_name;
        entry.content_html = *content;
        entry.word_count = object.get_u32("wordCount"sv).value_or(0);
        entry.added_at = UnixDateTime::from_milliseconds_since_epoch(object.get_i64("addedAt"sv).value_or(0));
        entry.read = object.get_bool("read"sv).value_or(false);

        m_next_id = max(m_next_id, entry.id + 1);
        m_entries.append(move(entry));
    });
}

void ReadingList::persist() const
{
    if (m_path.is_empty())
        return;

    JsonArray entries;
    for (auto const& entry : m_entries)
        entries.must_append(serialize_entry(entry, true));

    JsonObject json;
    json.set("version"sv, READING_LIST_VERSION);
    json.set("entries"sv, move(entries));

    if (auto result = write_json_file(m_path, json); result.is_error())
        warnln("Unable to save the reading list: {}", result.error());
}

}
