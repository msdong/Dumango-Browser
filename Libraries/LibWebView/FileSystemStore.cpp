/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Array.h>
#include <AK/Endian.h>
#include <AK/HashTable.h>
#include <AK/QuickSort.h>
#include <LibCore/DirIterator.h>
#include <LibCore/Directory.h>
#include <LibCore/File.h>
#include <LibCore/System.h>
#include <LibDatabase/Database.h>
#include <LibFileSystem/FileSystem.h>
#include <LibWebCommon/StorageAPI/StorageKey.h>
#include <LibWebView/FileSystemStore.h>
#include <LibWebView/StorageJar.h>

namespace WebView {

// The contents of the files: on disk beside the database, or in memory.
class FileSystemStore::Contents {
public:
    AK_ALLOC_WITH_KMALLOC;

    virtual ~Contents() = default;
    virtual ErrorOr<ByteBuffer> read(StringView name, u64 offset, u64 length) = 0;
    virtual ErrorOr<void> write(StringView name, u64 offset, ReadonlyBytes) = 0;
    virtual ErrorOr<void> truncate(StringView name, u64 size) = 0;
    virtual ErrorOr<void> copy(StringView from, StringView to) = 0;
    // Puts the contents of from in the place of to, which it replaces.
    virtual ErrorOr<void> replace(StringView from, StringView to) = 0;
    virtual void remove(StringView name) = 0;
    // Removes every content none of the names keeps, as what a crash left of a writable stream.
    virtual void remove_all_except(HashTable<ByteString> const& names) = 0;
};

namespace {

class DiskContents final : public FileSystemStore::Contents {
public:
    AK_ALLOC_WITH_KMALLOC;

    explicit DiskContents(ByteString directory)
        : m_directory(move(directory))
    {
    }

    virtual ErrorOr<ByteBuffer> read(StringView name, u64 offset, u64 length) override
    {
        auto file = TRY(open_file(name, Core::File::OpenMode::Read));
        TRY(file->seek(static_cast<i64>(offset), SeekMode::SetPosition));
        auto buffer = TRY(ByteBuffer::create_uninitialized(length));
        size_t total = 0;
        while (total < length) {
            auto bytes = TRY(file->read_some(buffer.bytes().slice(total)));
            if (bytes.is_empty())
                break;
            total += bytes.size();
        }
        buffer.resize(total);
        return buffer;
    }

    virtual ErrorOr<void> write(StringView name, u64 offset, ReadonlyBytes bytes) override
    {
        auto file = TRY(open_file(name, Core::File::OpenMode::ReadWrite));
        auto size = TRY(file->seek(0, SeekMode::FromEndPosition));
        // NB: A write past the end leaves zeros between, as the specification asks.
        if (offset > size)
            TRY(file->truncate(offset));
        TRY(file->seek(static_cast<i64>(offset), SeekMode::SetPosition));
        TRY(file->write_until_depleted(bytes));
        return {};
    }

    virtual ErrorOr<void> truncate(StringView name, u64 size) override
    {
        auto file = TRY(open_file(name, Core::File::OpenMode::ReadWrite));
        TRY(file->truncate(size));
        return {};
    }

    virtual ErrorOr<void> copy(StringView from, StringView to) override
    {
        auto source = TRY(open_file(from, Core::File::OpenMode::Read));
        auto destination = TRY(Core::File::open(path_of(to), Core::File::OpenMode::Write | Core::File::OpenMode::Truncate, 0600));
        Array<u8, 64 * KiB> buffer;
        while (true) {
            auto bytes = TRY(source->read_some(buffer));
            if (bytes.is_empty())
                break;
            TRY(destination->write_until_depleted(bytes));
        }
        return {};
    }

    virtual ErrorOr<void> replace(StringView from, StringView to) override
    {
        TRY(FileSystem::move_file(path_of(to), path_of(from)));
        return {};
    }

    virtual void remove(StringView name) override
    {
        auto path = path_of(name);
        if (FileSystem::exists(path))
            (void)FileSystem::remove(path, FileSystem::RecursionMode::Disallowed);
    }

    virtual void remove_all_except(HashTable<ByteString> const& names) override
    {
        Core::DirIterator iterator(m_directory, Core::DirIterator::SkipDots);
        while (iterator.has_next()) {
            auto name = iterator.next_path();
            // NB: The database and its journal live in the same directory.
            if (name.starts_with("FileSystem."sv))
                continue;
            if (!names.contains(name))
                remove(name);
        }
    }

private:
    ByteString path_of(StringView name) const { return ByteString::formatted("{}/{}", m_directory, name); }

    ErrorOr<NonnullOwnPtr<Core::File>> open_file(StringView name, Core::File::OpenMode mode) const
    {
        // NB: A file nothing was written to yet has no contents on disk, which reads as empty.
        if (has_flag(mode, Core::File::OpenMode::Write))
            return Core::File::open(path_of(name), mode, 0600);
        auto path = path_of(name);
        if (!FileSystem::exists(path))
            (void)TRY(Core::File::open(path, Core::File::OpenMode::Write, 0600));
        return Core::File::open(path, mode);
    }

    ByteString m_directory;
};

class MemoryContents final : public FileSystemStore::Contents {
public:
    AK_ALLOC_WITH_KMALLOC;

    virtual ErrorOr<ByteBuffer> read(StringView name, u64 offset, u64 length) override
    {
        auto it = m_contents.find(name);
        if (it == m_contents.end() || offset >= it->value.size())
            return ByteBuffer {};
        auto available = min<u64>(length, it->value.size() - offset);
        return ByteBuffer::copy(it->value.bytes().slice(offset, available));
    }

    virtual ErrorOr<void> write(StringView name, u64 offset, ReadonlyBytes bytes) override
    {
        auto& contents = m_contents.ensure(name);
        auto end = offset + bytes.size();
        if (end > contents.size()) {
            auto old_size = contents.size();
            TRY(contents.try_resize(end));
            if (offset > old_size)
                __builtin_memset(contents.data() + old_size, 0, offset - old_size);
        }
        if (!bytes.is_empty())
            __builtin_memcpy(contents.data() + offset, bytes.data(), bytes.size());
        return {};
    }

    virtual ErrorOr<void> truncate(StringView name, u64 size) override
    {
        auto& contents = m_contents.ensure(name);
        auto old_size = contents.size();
        TRY(contents.try_resize(size));
        if (size > old_size)
            __builtin_memset(contents.data() + old_size, 0, size - old_size);
        return {};
    }

    virtual ErrorOr<void> copy(StringView from, StringView to) override
    {
        auto it = m_contents.find(from);
        m_contents.set(to, it == m_contents.end() ? ByteBuffer {} : TRY(ByteBuffer::copy(it->value)));
        return {};
    }

    virtual ErrorOr<void> replace(StringView from, StringView to) override
    {
        auto contents = m_contents.take(from).value_or({});
        m_contents.set(to, move(contents));
        return {};
    }

    virtual void remove(StringView name) override { m_contents.remove(name); }

    virtual void remove_all_except(HashTable<ByteString> const&) override { }

private:
    HashMap<ByteString, ByteBuffer> m_contents;
};

// Reads a request, which a renderer wrote and so may be anything.
class RequestReader {
public:
    explicit RequestReader(ReadonlyBytes bytes)
        : m_bytes(bytes)
    {
    }

    bool failed() const { return m_failed; }

    u8 read_u8()
    {
        if (m_failed || m_offset + 1 > m_bytes.size())
            return fail<u8>();
        return m_bytes[m_offset++];
    }

    bool read_bool() { return read_u8() != 0; }

    u32 read_u32()
    {
        if (m_failed || m_offset + 4 > m_bytes.size())
            return fail<u32>();
        u32 value = 0;
        __builtin_memcpy(&value, m_bytes.data() + m_offset, 4);
        m_offset += 4;
        return AK::convert_between_host_and_little_endian(value);
    }

    u64 read_u64()
    {
        if (m_failed || m_offset + 8 > m_bytes.size())
            return fail<u64>();
        u64 value = 0;
        __builtin_memcpy(&value, m_bytes.data() + m_offset, 8);
        m_offset += 8;
        return AK::convert_between_host_and_little_endian(value);
    }

    String read_string()
    {
        auto length = read_u32();
        if (m_failed || length > maximum_name_length || m_offset + length > m_bytes.size())
            return fail<String>();
        auto string = String::from_utf8(StringView { m_bytes.slice(m_offset, length) });
        m_offset += length;
        if (string.is_error())
            return fail<String>();
        return string.release_value();
    }

    Vector<String> read_path()
    {
        auto count = read_u32();
        if (m_failed || count > maximum_path_depth)
            return fail<Vector<String>>();
        Vector<String> path;
        for (u32 i = 0; i < count && !m_failed; ++i)
            path.append(read_string());
        return path;
    }

    ReadonlyBytes read_bytes()
    {
        auto length = read_u64();
        if (m_failed || length > m_bytes.size() - m_offset)
            return fail<ReadonlyBytes>();
        auto bytes = m_bytes.slice(m_offset, length);
        m_offset += length;
        return bytes;
    }

    static constexpr u32 maximum_name_length = 4096;
    static constexpr u32 maximum_path_depth = 1024;

private:
    template<typename T>
    T fail()
    {
        m_failed = true;
        return T {};
    }

    ReadonlyBytes m_bytes;
    size_t m_offset { 0 };
    bool m_failed { false };
};

class ResponseWriter {
public:
    explicit ResponseWriter(FileSystemStore::Status status) { append_u8(to_underlying(status)); }

    void append_u8(u8 value) { m_buffer.append(value); }

    void append_u64(u64 value)
    {
        auto little_endian = AK::convert_between_host_and_little_endian(value);
        m_buffer.append(reinterpret_cast<u8 const*>(&little_endian), 8);
    }

    void append_string(String const& string)
    {
        auto bytes = string.bytes();
        u32 length = AK::convert_between_host_and_little_endian(static_cast<u32>(bytes.size()));
        m_buffer.append(reinterpret_cast<u8 const*>(&length), 4);
        m_buffer.append(bytes);
    }

    void append_bytes(ReadonlyBytes bytes)
    {
        append_u64(bytes.size());
        m_buffer.append(bytes);
    }

    ByteBuffer take() { return move(m_buffer); }

private:
    ByteBuffer m_buffer;
};

ByteBuffer status_response(FileSystemStore::Status status)
{
    return ResponseWriter { status }.take();
}

// https://fs.spec.whatwg.org/#valid-file-name
bool is_valid_file_name(String const& name)
{
    // A valid file name is a string that is not an empty string, is not equal to "." or "..", and does not contain '/'
    // or any other character used as path separator on the underlying platform.
    // NB: The names are not used on the underlying platform, contents go by number; '\\' is refused on every
    //     platform alike, so that a site behaves the same on Linux and Windows.
    if (name.is_empty() || name == "."sv || name == ".."sv)
        return false;
    return !name.bytes_as_string_view().contains('/') && !name.bytes_as_string_view().contains('\\');
}

i64 now_in_milliseconds()
{
    return UnixDateTime::now().milliseconds_since_epoch();
}

i64 now_in_seconds()
{
    return UnixDateTime::now().seconds_since_epoch();
}

ByteString content_name(u64 entry)
{
    return ByteString::number(entry);
}

// The most a single read of an access handle returns, so that no request asks the browser process for everything.
constexpr u64 maximum_read_length = 256 * MiB;

}

static ErrorOr<Database::MigrationOutcome> migrate_schema(Database::Database& database)
{
    auto migrations = to_array<Database::Migration>({
        {
            .version = 1,
            .sql = R"#(
                CREATE TABLE IF NOT EXISTS FileSystemEntries (
                    id INTEGER PRIMARY KEY,
                    storage_key TEXT NOT NULL,
                    parent INTEGER NOT NULL,
                    name TEXT NOT NULL,
                    kind INTEGER NOT NULL,
                    size INTEGER NOT NULL,
                    modified INTEGER NOT NULL,
                    last_access INTEGER NOT NULL
                );
                CREATE INDEX IF NOT EXISTS FileSystemEntriesByStorageKey ON FileSystemEntries (storage_key);
            )#"sv,
        },
    });
    return database.migrate("FileSystem"sv, migrations);
}

ErrorOr<NonnullOwnPtr<FileSystemStore>> FileSystemStore::create(ByteString directory)
{
    TRY(Core::Directory::create(directory, Core::Directory::CreateDirectories::Yes, 0700));
    auto database = TRY(Database::Database::create(directory, "FileSystem"sv, { .busy_timeout_in_milliseconds = Database::Database::PREVIOUS_WRITER_TIMEOUT_IN_MILLISECONDS }));
    if (TRY(migrate_schema(*database)) != Database::MigrationOutcome::Success)
        return Error::from_string_literal("The file system database was made by a newer version");
    auto store = adopt_own(*new FileSystemStore(move(database), make<DiskContents>(move(directory)), quota_in_bytes));
    TRY(store->load());
    return store;
}

ErrorOr<NonnullOwnPtr<FileSystemStore>> FileSystemStore::create_transient()
{
    auto database = TRY(Database::Database::create_memory_backed());
    TRY(migrate_schema(*database));
    auto store = adopt_own(*new FileSystemStore(move(database), make<MemoryContents>(), transient_quota_in_bytes));
    TRY(store->load());
    return store;
}

FileSystemStore::FileSystemStore(NonnullRefPtr<Database::Database> database, NonnullOwnPtr<Contents> contents, u64 quota)
    : m_database(move(database))
    , m_contents(move(contents))
    , m_quota(quota)
{
}

FileSystemStore::~FileSystemStore() = default;

u64 FileSystemStore::allocate_owner_id()
{
    static u64 s_next_owner_id = 1;
    return s_next_owner_id++;
}

ErrorOr<void> FileSystemStore::load()
{
    m_statements.insert = TRY(m_database->prepare_statement("INSERT INTO FileSystemEntries (id, storage_key, parent, name, kind, size, modified, last_access) VALUES (?, ?, ?, ?, ?, ?, ?, ?);"sv));
    m_statements.update_size = TRY(m_database->prepare_statement("UPDATE FileSystemEntries SET size = ?, modified = ? WHERE id = ?;"sv));
    m_statements.update_place = TRY(m_database->prepare_statement("UPDATE FileSystemEntries SET parent = ?, name = ? WHERE id = ?;"sv));
    m_statements.remove = TRY(m_database->prepare_statement("DELETE FROM FileSystemEntries WHERE id = ?;"sv));
    m_statements.touch = TRY(m_database->prepare_statement("UPDATE FileSystemEntries SET last_access = ? WHERE storage_key = ?;"sv));
    m_statements.select_all = TRY(m_database->prepare_statement("SELECT id, storage_key, parent, name, kind, size, modified, last_access FROM FileSystemEntries;"sv));

    m_database->execute_statement(m_statements.select_all, [&](auto statement) -> ErrorOr<void> {
        Entry entry;
        entry.id = static_cast<u64>(m_database->result_column<i64>(statement, 0));
        entry.storage_key = m_database->result_column<String>(statement, 1);
        entry.parent = static_cast<u64>(m_database->result_column<i64>(statement, 2));
        entry.name = m_database->result_column<String>(statement, 3);
        entry.kind = m_database->result_column<i64>(statement, 4) == 1 ? Kind::Directory : Kind::File;
        entry.size = static_cast<u64>(max<i64>(0, m_database->result_column<i64>(statement, 5)));
        entry.modified_ms = m_database->result_column<i64>(statement, 6);
        entry.last_access_s = m_database->result_column<i64>(statement, 7);
        m_next_entry_id = max(m_next_entry_id, entry.id + 1);
        m_entries.set(entry.id, move(entry));
        return {};
    });

    // NB: An entry whose parent is gone, as after a crash in the middle of a removal, goes too.
    Vector<u64> orphans;
    for (auto const& [id, entry] : m_entries) {
        if (entry.parent == 0) {
            if (m_roots.contains(entry.storage_key))
                orphans.append(id);
            else
                m_roots.set(entry.storage_key, id);
            continue;
        }
        auto parent = m_entries.find(entry.parent);
        if (parent == m_entries.end() || parent->value.kind != Kind::Directory || parent->value.storage_key != entry.storage_key) {
            orphans.append(id);
            continue;
        }
        m_children.ensure(entry.parent).set(entry.name, id);
    }
    for (auto id : orphans) {
        if (m_entries.contains(id))
            remove_entry_recursively(id);
    }

    HashTable<ByteString> contents;
    for (auto const& [id, entry] : m_entries) {
        if (entry.kind == Kind::File) {
            contents.set(content_name(id));
            m_usage.ensure(entry.storage_key) += entry.size;
        }
    }
    m_contents->remove_all_except(contents);

    if (auto result = m_database->start_writing_in_background(); result.is_error())
        warnln("The file system database is written on the main thread: {}", result.error());
    return {};
}

Optional<u64> FileSystemStore::root_of(String const& storage_key, bool create)
{
    if (auto root = m_roots.get(storage_key); root.has_value())
        return *root;
    if (!create)
        return {};
    auto root = insert_entry(storage_key, 0, String {}, Kind::Directory);
    if (root.is_error())
        return {};
    m_roots.set(storage_key, root.value());
    return root.value();
}

Optional<u64> FileSystemStore::child_of(u64 parent, String const& name) const
{
    auto children = m_children.find(parent);
    if (children == m_children.end())
        return {};
    return children->value.get(name);
}

FileSystemStore::Status FileSystemStore::resolve(String const& storage_key, Vector<String> const& path, u64& entry, bool create_root)
{
    auto root = root_of(storage_key, create_root);
    if (!root.has_value())
        return create_root ? Status::Failed : Status::NotFound;
    entry = *root;
    for (auto const& name : path) {
        auto const& current = m_entries.get(entry).value();
        if (current.kind != Kind::Directory)
            return Status::NotFound;
        auto child = child_of(entry, name);
        if (!child.has_value())
            return Status::NotFound;
        entry = *child;
    }
    return Status::Ok;
}

ErrorOr<u64> FileSystemStore::insert_entry(String const& storage_key, u64 parent, String const& name, Kind kind)
{
    auto modified = now_in_milliseconds();
    auto last_access = now_in_seconds();
    // NB: The entries are all in memory, so the store numbers them itself rather than wait for the database to do so.
    auto id = m_next_entry_id++;
    m_database->execute_write(
        m_statements.insert,
        static_cast<i64>(id), storage_key, static_cast<i64>(parent), name, static_cast<i64>(to_underlying(kind)), static_cast<i64>(0), modified, last_access);

    Entry entry { id, storage_key, parent, name, kind, 0, modified, last_access };
    m_entries.set(entry.id, entry);
    if (parent != 0)
        m_children.ensure(parent).set(name, entry.id);
    return entry.id;
}

void FileSystemStore::remove_entry_recursively(u64 id)
{
    auto entry = m_entries.take(id);
    if (!entry.has_value())
        return;
    if (auto children = m_children.take(id); children.has_value()) {
        for (auto const& [name, child] : *children)
            remove_entry_recursively(child);
    }
    if (entry->parent != 0) {
        if (auto siblings = m_children.find(entry->parent); siblings != m_children.end())
            siblings->value.remove(entry->name);
    } else if (auto root = m_roots.get(entry->storage_key); root.has_value() && *root == id) {
        m_roots.remove(entry->storage_key);
    }
    if (entry->kind == Kind::File) {
        if (auto usage = m_usage.find(entry->storage_key); usage != m_usage.end())
            usage->value -= min(usage->value, entry->size);
        m_contents->remove(content_name(id));
    }
    m_locks.remove(id);
    m_database->execute_write(m_statements.remove, static_cast<i64>(id));
}

void FileSystemStore::set_size(Entry& entry, u64 size)
{
    auto& usage = m_usage.ensure(entry.storage_key);
    usage = usage - min(usage, entry.size) + size;
    entry.size = size;
    entry.modified_ms = now_in_milliseconds();
    m_database->execute_write(m_statements.update_size, static_cast<i64>(size), entry.modified_ms, static_cast<i64>(entry.id));
}

void FileSystemStore::touch(String const& storage_key)
{
    auto root = m_roots.get(storage_key);
    if (!root.has_value())
        return;
    auto& entry = m_entries.get(*root).value();
    auto now = now_in_seconds();
    // NB: The time of the last access only tells which data a deletion of recent data removes, so a minute is precise
    //     enough, and spares the database a write for every request.
    if (now - entry.last_access_s < 60)
        return;
    for (auto& [id, other] : m_entries) {
        if (other.storage_key == storage_key)
            other.last_access_s = now;
    }
    m_database->execute_write(m_statements.touch, now, storage_key);
}

u64 FileSystemStore::usage(String const& storage_key) const
{
    u64 usage = m_usage.get(storage_key).value_or(0);
    for (auto const& [id, writer] : m_writers) {
        if (auto entry = m_entries.get(writer.entry); entry.has_value() && entry->storage_key == storage_key)
            usage += writer.size;
    }
    return usage;
}

u64 FileSystemStore::quota_left(String const& storage_key, u64 other_usage) const
{
    auto used = usage(storage_key) + other_usage;
    return used >= m_quota ? 0 : m_quota - used;
}

bool FileSystemStore::is_locked(u64 entry) const
{
    auto lock = m_locks.get(entry);
    return lock.has_value() && lock->count > 0;
}

bool FileSystemStore::subtree_is_locked(u64 entry) const
{
    if (is_locked(entry))
        return true;
    auto children = m_children.find(entry);
    if (children == m_children.end())
        return false;
    for (auto const& [name, child] : children->value) {
        if (subtree_is_locked(child))
            return true;
    }
    return false;
}

// https://fs.spec.whatwg.org/#file-entry-lock-take
FileSystemStore::Status FileSystemStore::take_lock(u64 entry, LockType type, u8 shared_kind)
{
    auto& lock = m_locks.ensure(entry);
    if (lock.count == 0) {
        lock = { type, shared_kind, 1 };
        return Status::Ok;
    }
    if (type == LockType::Shared && lock.type == LockType::Shared && lock.shared_kind == shared_kind) {
        ++lock.count;
        return Status::Ok;
    }
    return Status::NoModificationAllowed;
}

// https://fs.spec.whatwg.org/#file-entry-lock-release
void FileSystemStore::release_lock(u64 entry)
{
    auto lock = m_locks.find(entry);
    if (lock == m_locks.end())
        return;
    if (lock->value.count > 0)
        --lock->value.count;
    if (lock->value.count == 0)
        m_locks.remove(lock);
}

FileSystemStore::Writer* FileSystemStore::writer_of(u64 owner, u64 id)
{
    auto writer = m_writers.find(id);
    if (writer == m_writers.end() || writer->value.owner != owner)
        return nullptr;
    return &writer->value;
}

FileSystemStore::AccessHandle* FileSystemStore::access_handle_of(u64 owner, u64 id)
{
    auto handle = m_access_handles.find(id);
    if (handle == m_access_handles.end() || handle->value.owner != owner)
        return nullptr;
    return &handle->value;
}

void FileSystemStore::close_writer(u64 id, bool commit)
{
    auto writer = m_writers.take(id);
    if (!writer.has_value())
        return;
    auto entry = m_entries.find(writer->entry);
    if (commit && entry != m_entries.end() && !m_contents->replace(writer->swap, content_name(writer->entry)).is_error())
        set_size(entry->value, writer->size);
    else
        m_contents->remove(writer->swap);
    release_lock(writer->entry);
}

void FileSystemStore::owner_did_disconnect(u64 owner)
{
    Vector<u64> writers;
    for (auto const& [id, writer] : m_writers) {
        if (writer.owner == owner)
            writers.append(id);
    }
    // NB: A stream that was not closed is aborted: its changes never reach the file.
    for (auto id : writers)
        close_writer(id, false);

    Vector<u64> handles;
    for (auto const& [id, handle] : m_access_handles) {
        if (handle.owner == owner)
            handles.append(id);
    }
    for (auto id : handles) {
        auto handle = m_access_handles.take(id);
        release_lock(handle->entry);
    }
}

void FileSystemStore::remove_storage_key(String const& storage_key)
{
    auto root = m_roots.get(storage_key);
    if (!root.has_value())
        return;

    Vector<u64> writers;
    for (auto const& [id, writer] : m_writers) {
        if (auto entry = m_entries.get(writer.entry); entry.has_value() && entry->storage_key == storage_key)
            writers.append(id);
    }
    for (auto id : writers)
        close_writer(id, false);

    Vector<u64> handles;
    for (auto const& [id, handle] : m_access_handles) {
        if (auto entry = m_entries.get(handle.entry); entry.has_value() && entry->storage_key == storage_key)
            handles.append(id);
    }
    for (auto id : handles)
        m_access_handles.remove(id);

    remove_entry_recursively(*root);
    m_usage.remove(storage_key);
}

HashMap<String, u64> FileSystemStore::usage_by_site() const
{
    HashMap<String, u64> usage;
    for (auto const& [storage_key, root] : m_roots) {
        auto site = site_of_storage_key(storage_key);
        if (!site.has_value())
            continue;
        auto bytes = m_usage.get(storage_key).value_or(0);
        // NB: An empty file system still counts as data the site keeps.
        usage.ensure(site.release_value()) += bytes;
    }
    return usage;
}

size_t FileSystemStore::remove_for_site(StringView site)
{
    if (site.is_empty())
        return 0;
    Vector<String> storage_keys;
    for (auto const& [storage_key, root] : m_roots) {
        if (storage_key_belongs_to_site(storage_key, site))
            storage_keys.append(storage_key);
    }
    for (auto const& storage_key : storage_keys)
        remove_storage_key(storage_key);
    return storage_keys.size();
}

size_t FileSystemStore::remove_for_origin(StringView serialized_origin)
{
    if (serialized_origin.is_empty())
        return 0;
    Vector<String> storage_keys;
    for (auto const& [storage_key, root] : m_roots) {
        if (Web::StorageAPI::parts_of_storage_key_string(storage_key).origin == serialized_origin)
            storage_keys.append(storage_key);
    }
    for (auto const& storage_key : storage_keys)
        remove_storage_key(storage_key);
    return storage_keys.size();
}

void FileSystemStore::remove_accessed_since(UnixDateTime since)
{
    Vector<String> storage_keys;
    for (auto const& [storage_key, root] : m_roots) {
        if (m_entries.get(root)->last_access_s >= since.seconds_since_epoch())
            storage_keys.append(storage_key);
    }
    for (auto const& storage_key : storage_keys)
        remove_storage_key(storage_key);
}

u64 FileSystemStore::size_accessed_since(UnixDateTime since) const
{
    u64 size = 0;
    for (auto const& [storage_key, root] : m_roots) {
        if (m_entries.get(root)->last_access_s >= since.seconds_since_epoch())
            size += m_usage.get(storage_key).value_or(0);
    }
    return size;
}

ByteBuffer FileSystemStore::handle_request(u64 owner, String const& storage_key, ReadonlyBytes request, u64 other_usage)
{
    RequestReader reader { request };
    auto operation = static_cast<Operation>(reader.read_u8());
    if (reader.failed())
        return status_response(Status::Failed);

    touch(storage_key);

    auto failed_or = [&](Status status) {
        return status_response(reader.failed() ? Status::Failed : status);
    };

    switch (operation) {
    case Operation::GetDirectoryHandle:
    case Operation::GetFileHandle: {
        auto path = reader.read_path();
        auto name = reader.read_string();
        auto create = reader.read_bool();
        if (reader.failed())
            return failed_or(Status::Failed);
        if (!is_valid_file_name(name))
            return status_response(Status::InvalidName);
        u64 directory = 0;
        if (auto status = resolve(storage_key, path, directory, true); status != Status::Ok)
            return status_response(status);
        if (m_entries.get(directory)->kind != Kind::Directory)
            return status_response(Status::TypeMismatch);
        auto kind = operation == Operation::GetDirectoryHandle ? Kind::Directory : Kind::File;
        if (auto child = child_of(directory, name); child.has_value())
            return status_response(m_entries.get(*child)->kind == kind ? Status::Ok : Status::TypeMismatch);
        if (!create)
            return status_response(Status::NotFound);
        if (insert_entry(storage_key, directory, name, kind).is_error())
            return status_response(Status::Failed);
        return status_response(Status::Ok);
    }

    case Operation::GetEntryKind: {
        auto path = reader.read_path();
        if (reader.failed())
            return failed_or(Status::Failed);
        u64 entry = 0;
        if (auto status = resolve(storage_key, path, entry, true); status != Status::Ok)
            return status_response(status);
        ResponseWriter response { Status::Ok };
        response.append_u8(to_underlying(m_entries.get(entry)->kind));
        return response.take();
    }

    case Operation::RemoveEntry: {
        auto path = reader.read_path();
        auto name = reader.read_string();
        auto recursive = reader.read_bool();
        if (reader.failed())
            return failed_or(Status::Failed);
        u64 directory = 0;
        if (auto status = resolve(storage_key, path, directory, true); status != Status::Ok)
            return status_response(status);
        // NB: The root of a file system is not removed, only emptied, as removing the root handle does in other
        //     browsers.
        if (name.is_empty() && path.is_empty()) {
            if (subtree_is_locked(directory))
                return status_response(Status::NoModificationAllowed);
            Vector<u64> children;
            if (auto it = m_children.find(directory); it != m_children.end()) {
                for (auto const& [child_name, child] : it->value)
                    children.append(child);
            }
            for (auto child : children)
                remove_entry_recursively(child);
            return status_response(Status::Ok);
        }
        if (!is_valid_file_name(name))
            return status_response(Status::InvalidName);
        if (m_entries.get(directory)->kind != Kind::Directory)
            return status_response(Status::TypeMismatch);
        auto child = child_of(directory, name);
        if (!child.has_value())
            return status_response(Status::NotFound);
        if (subtree_is_locked(*child))
            return status_response(Status::NoModificationAllowed);
        auto children = m_children.find(*child);
        if (!recursive && children != m_children.end() && !children->value.is_empty())
            return status_response(Status::InvalidModification);
        remove_entry_recursively(*child);
        return status_response(Status::Ok);
    }

    case Operation::List: {
        auto path = reader.read_path();
        if (reader.failed())
            return failed_or(Status::Failed);
        u64 directory = 0;
        if (auto status = resolve(storage_key, path, directory, true); status != Status::Ok)
            return status_response(status);
        if (m_entries.get(directory)->kind != Kind::Directory)
            return status_response(Status::TypeMismatch);
        Vector<u64> children;
        if (auto it = m_children.find(directory); it != m_children.end()) {
            for (auto const& [name, child] : it->value)
                children.append(child);
        }
        quick_sort(children);
        ResponseWriter response { Status::Ok };
        response.append_u64(children.size());
        for (auto child : children) {
            auto const& entry = m_entries.get(child).value();
            response.append_string(entry.name);
            response.append_u8(to_underlying(entry.kind));
        }
        return response.take();
    }

    case Operation::GetFile: {
        auto path = reader.read_path();
        if (reader.failed())
            return failed_or(Status::Failed);
        u64 file = 0;
        if (auto status = resolve(storage_key, path, file, true); status != Status::Ok)
            return status_response(status);
        auto const& entry = m_entries.get(file).value();
        if (entry.kind != Kind::File)
            return status_response(Status::TypeMismatch);
        auto contents = m_contents->read(content_name(file), 0, entry.size);
        if (contents.is_error())
            return status_response(Status::Failed);
        ResponseWriter response { Status::Ok };
        response.append_u64(static_cast<u64>(entry.modified_ms));
        response.append_bytes(contents.value());
        return response.take();
    }

    case Operation::Move: {
        auto path = reader.read_path();
        auto destination_path = reader.read_path();
        auto new_name = reader.read_string();
        if (reader.failed())
            return failed_or(Status::Failed);
        if (path.is_empty())
            return status_response(Status::NoModificationAllowed);
        if (!is_valid_file_name(new_name))
            return status_response(Status::InvalidName);
        u64 source = 0;
        if (auto status = resolve(storage_key, path, source, true); status != Status::Ok)
            return status_response(status);
        u64 destination = 0;
        if (auto status = resolve(storage_key, destination_path, destination, true); status != Status::Ok)
            return status_response(status);
        if (m_entries.get(destination)->kind != Kind::Directory)
            return status_response(Status::TypeMismatch);
        // NB: A directory cannot move into itself or anything inside it.
        for (auto ancestor = destination; ancestor != 0; ancestor = m_entries.get(ancestor)->parent) {
            if (ancestor == source)
                return status_response(Status::InvalidModification);
        }
        if (subtree_is_locked(source))
            return status_response(Status::NoModificationAllowed);
        auto& entry = m_entries.get(source).value();
        if (auto existing = child_of(destination, new_name); existing.has_value()) {
            if (*existing == source)
                return status_response(Status::Ok);
            // NB: A file replaces a file of the same name, as a file system does on a rename.
            if (entry.kind != Kind::File || m_entries.get(*existing)->kind != Kind::File)
                return status_response(Status::InvalidModification);
            if (is_locked(*existing))
                return status_response(Status::NoModificationAllowed);
            remove_entry_recursively(*existing);
        }
        if (auto siblings = m_children.find(entry.parent); siblings != m_children.end())
            siblings->value.remove(entry.name);
        entry.parent = destination;
        entry.name = new_name;
        m_children.ensure(destination).set(new_name, source);
        m_database->execute_write(m_statements.update_place, static_cast<i64>(destination), new_name, static_cast<i64>(source));
        return status_response(Status::Ok);
    }

    case Operation::OpenWritable: {
        auto path = reader.read_path();
        auto keep_existing_data = reader.read_bool();
        auto exclusive = reader.read_bool();
        if (reader.failed())
            return failed_or(Status::Failed);
        u64 file = 0;
        if (auto status = resolve(storage_key, path, file, true); status != Status::Ok)
            return status_response(status);
        auto const& entry = m_entries.get(file).value();
        if (entry.kind != Kind::File)
            return status_response(Status::TypeMismatch);
        if (keep_existing_data && entry.size > quota_left(storage_key, other_usage))
            return status_response(Status::QuotaExceeded);
        if (auto status = take_lock(file, exclusive ? LockType::Exclusive : LockType::Shared, 1); status != Status::Ok)
            return status_response(status);

        auto id = m_next_handle_id++;
        Writer writer { owner, file, ByteString::formatted("{}.swap{}", file, m_next_swap_id++), 0, exclusive };
        auto prepared = keep_existing_data ? m_contents->copy(content_name(file), writer.swap) : m_contents->truncate(writer.swap, 0);
        if (prepared.is_error()) {
            m_contents->remove(writer.swap);
            release_lock(file);
            return status_response(Status::Failed);
        }
        writer.size = keep_existing_data ? entry.size : 0;
        m_writers.set(id, move(writer));
        ResponseWriter response { Status::Ok };
        response.append_u64(id);
        return response.take();
    }

    case Operation::WritableWrite: {
        auto id = reader.read_u64();
        auto position = reader.read_u64();
        auto bytes = reader.read_bytes();
        if (reader.failed())
            return failed_or(Status::Failed);
        auto* writer = writer_of(owner, id);
        if (!writer)
            return status_response(Status::InvalidState);
        Checked<u64> end = position;
        end += bytes.size();
        if (end.has_overflow())
            return status_response(Status::QuotaExceeded);
        auto new_size = max(end.value(), writer->size);
        if (new_size - writer->size > quota_left(storage_key, other_usage))
            return status_response(Status::QuotaExceeded);
        if (m_contents->write(writer->swap, position, bytes).is_error())
            return status_response(Status::Failed);
        writer->size = new_size;
        return status_response(Status::Ok);
    }

    case Operation::WritableTruncate: {
        auto id = reader.read_u64();
        auto size = reader.read_u64();
        if (reader.failed())
            return failed_or(Status::Failed);
        auto* writer = writer_of(owner, id);
        if (!writer)
            return status_response(Status::InvalidState);
        if (size > writer->size && size - writer->size > quota_left(storage_key, other_usage))
            return status_response(Status::QuotaExceeded);
        if (m_contents->truncate(writer->swap, size).is_error())
            return status_response(Status::Failed);
        writer->size = size;
        return status_response(Status::Ok);
    }

    case Operation::WritableClose: {
        auto id = reader.read_u64();
        auto commit = reader.read_bool();
        if (reader.failed())
            return failed_or(Status::Failed);
        if (!writer_of(owner, id))
            return status_response(Status::InvalidState);
        auto entry_exists = m_entries.contains(m_writers.get(id)->entry);
        close_writer(id, commit);
        // NB: The file the stream wrote to may have been removed meanwhile.
        return status_response(entry_exists || !commit ? Status::Ok : Status::NotFound);
    }

    case Operation::OpenAccessHandle: {
        auto path = reader.read_path();
        auto mode = reader.read_u8();
        if (reader.failed() || mode > 2)
            return failed_or(Status::Failed);
        u64 file = 0;
        if (auto status = resolve(storage_key, path, file, true); status != Status::Ok)
            return status_response(status);
        if (m_entries.get(file)->kind != Kind::File)
            return status_response(Status::TypeMismatch);
        // https://fs.spec.whatwg.org/#dom-filesystemfilehandle-createsyncaccesshandle
        // "readwrite" takes an exclusive lock, "read-only" and "readwrite-unsafe" each a shared lock of their own.
        auto status = mode == 0 ? take_lock(file, LockType::Exclusive, 0) : take_lock(file, LockType::Shared, static_cast<u8>(1 + mode));
        if (status != Status::Ok)
            return status_response(status);
        auto id = m_next_handle_id++;
        m_access_handles.set(id, { owner, file, mode == 1, mode });
        ResponseWriter response { Status::Ok };
        response.append_u64(id);
        return response.take();
    }

    case Operation::AccessRead: {
        auto id = reader.read_u64();
        auto offset = reader.read_u64();
        auto length = reader.read_u64();
        if (reader.failed())
            return failed_or(Status::Failed);
        auto* handle = access_handle_of(owner, id);
        if (!handle)
            return status_response(Status::InvalidState);
        auto entry = m_entries.get(handle->entry);
        if (!entry.has_value())
            return status_response(Status::NotFound);
        ByteBuffer contents;
        if (offset < entry->size) {
            auto result = m_contents->read(content_name(handle->entry), offset, min(min(length, maximum_read_length), entry->size - offset));
            if (result.is_error())
                return status_response(Status::Failed);
            contents = result.release_value();
        }
        ResponseWriter response { Status::Ok };
        response.append_bytes(contents);
        return response.take();
    }

    case Operation::AccessWrite: {
        auto id = reader.read_u64();
        auto offset = reader.read_u64();
        auto bytes = reader.read_bytes();
        if (reader.failed())
            return failed_or(Status::Failed);
        auto* handle = access_handle_of(owner, id);
        if (!handle)
            return status_response(Status::InvalidState);
        if (handle->read_only)
            return status_response(Status::NoModificationAllowed);
        auto entry = m_entries.find(handle->entry);
        if (entry == m_entries.end())
            return status_response(Status::NotFound);
        Checked<u64> end = offset;
        end += bytes.size();
        if (end.has_overflow())
            return status_response(Status::QuotaExceeded);
        auto new_size = max(end.value(), entry->value.size);
        if (new_size - entry->value.size > quota_left(storage_key, other_usage))
            return status_response(Status::QuotaExceeded);
        if (m_contents->write(content_name(handle->entry), offset, bytes).is_error())
            return status_response(Status::Failed);
        if (new_size != entry->value.size)
            set_size(entry->value, new_size);
        else
            entry->value.modified_ms = now_in_milliseconds();
        ResponseWriter response { Status::Ok };
        response.append_u64(bytes.size());
        return response.take();
    }

    case Operation::AccessTruncate: {
        auto id = reader.read_u64();
        auto size = reader.read_u64();
        if (reader.failed())
            return failed_or(Status::Failed);
        auto* handle = access_handle_of(owner, id);
        if (!handle)
            return status_response(Status::InvalidState);
        if (handle->read_only)
            return status_response(Status::NoModificationAllowed);
        auto entry = m_entries.find(handle->entry);
        if (entry == m_entries.end())
            return status_response(Status::NotFound);
        if (size > entry->value.size && size - entry->value.size > quota_left(storage_key, other_usage))
            return status_response(Status::QuotaExceeded);
        if (m_contents->truncate(content_name(handle->entry), size).is_error())
            return status_response(Status::Failed);
        set_size(entry->value, size);
        return status_response(Status::Ok);
    }

    case Operation::AccessGetSize: {
        auto id = reader.read_u64();
        if (reader.failed())
            return failed_or(Status::Failed);
        auto* handle = access_handle_of(owner, id);
        if (!handle)
            return status_response(Status::InvalidState);
        auto entry = m_entries.get(handle->entry);
        ResponseWriter response { Status::Ok };
        response.append_u64(entry.has_value() ? entry->size : 0);
        return response.take();
    }

    case Operation::AccessFlush: {
        auto id = reader.read_u64();
        if (reader.failed())
            return failed_or(Status::Failed);
        auto* handle = access_handle_of(owner, id);
        if (!handle)
            return status_response(Status::InvalidState);
        if (handle->read_only)
            return status_response(Status::NoModificationAllowed);
        if (auto entry = m_entries.find(handle->entry); entry != m_entries.end())
            m_database->execute_write(m_statements.update_size, static_cast<i64>(entry->value.size), entry->value.modified_ms, static_cast<i64>(entry->value.id));
        return status_response(Status::Ok);
    }

    case Operation::AccessClose: {
        auto id = reader.read_u64();
        if (reader.failed())
            return failed_or(Status::Failed);
        auto* handle = access_handle_of(owner, id);
        if (!handle)
            return status_response(Status::Ok);
        if (auto entry = m_entries.find(handle->entry); entry != m_entries.end())
            m_database->execute_write(m_statements.update_size, static_cast<i64>(entry->value.size), entry->value.modified_ms, static_cast<i64>(entry->value.id));
        release_lock(handle->entry);
        m_access_handles.remove(id);
        return status_response(Status::Ok);
    }
    }

    return status_response(Status::Failed);
}

}
