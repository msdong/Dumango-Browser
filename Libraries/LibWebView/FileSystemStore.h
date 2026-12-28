/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/ByteString.h>
#include <AK/HashMap.h>
#include <AK/NonnullOwnPtr.h>
#include <AK/NonnullRefPtr.h>
#include <AK/String.h>
#include <AK/Time.h>
#include <LibDatabase/Forward.h>
#include <LibWebView/Forward.h>

namespace WebView {

// The origin private file systems of a browsing session, https://fs.spec.whatwg.org/#sandboxed-filesystem
//
// The browser process keeps them: a renderer only asks for what a script of a storage key does, and the key is always
// the one the browser process itself obtained for the asking environment. The tree of entries lives in a database, the
// contents of the files beside it, each file under its number, so that names of any kind work on every platform. A
// private session and a profile without a database keep everything in memory.
class WEBVIEW_API FileSystemStore {
    AK_MAKE_NONCOPYABLE(FileSystemStore);
    AK_MAKE_NONMOVABLE(FileSystemStore);

public:
    AK_ALLOC_WITH_KMALLOC;

    // The requests and responses a renderer exchanges with the store, which Libraries/LibWeb/Bindings/Rust/src/
    // file_system/client.rs writes and reads the same way.
    enum class Operation : u8 {
        GetDirectoryHandle = 1,
        GetFileHandle = 2,
        RemoveEntry = 3,
        List = 4,
        GetFile = 5,
        Move = 6,
        OpenWritable = 7,
        WritableWrite = 8,
        WritableTruncate = 9,
        WritableClose = 10,
        OpenAccessHandle = 11,
        AccessRead = 12,
        AccessWrite = 13,
        AccessTruncate = 14,
        AccessGetSize = 15,
        AccessFlush = 16,
        AccessClose = 17,
        GetEntryKind = 18,
    };

    enum class Status : u8 {
        Ok = 0,
        NotFound = 1,
        TypeMismatch = 2,
        InvalidModification = 3,
        NoModificationAllowed = 4,
        QuotaExceeded = 5,
        InvalidState = 6,
        Unavailable = 7,
        InvalidName = 8,
        Failed = 9,
    };

    enum class Kind : u8 {
        File = 0,
        Directory = 1,
    };

    class Contents;

    static ErrorOr<NonnullOwnPtr<FileSystemStore>> create(ByteString directory);
    static ErrorOr<NonnullOwnPtr<FileSystemStore>> create_transient();
    ~FileSystemStore();

    // Answers one request of a renderer for the storage key. The owner is the connection the request came over: what it
    // opens (writable streams, access handles) only it may use, and what it holds goes when it goes. Other usage is what
    // the storage key keeps elsewhere, which counts toward the same quota.
    ByteBuffer handle_request(u64 owner, String const& storage_key, ReadonlyBytes request, u64 other_usage);
    void owner_did_disconnect(u64 owner);
    static u64 allocate_owner_id();

    u64 usage(String const& storage_key) const;
    // What the file systems of each site take, the site being a registrable domain or a host of its own.
    HashMap<String, u64> usage_by_site() const;
    // Removes the file systems of every storage key of the site. Returns how many there were.
    size_t remove_for_site(StringView site);
    // The files of the origin, in every partition they are kept in.
    size_t remove_for_origin(StringView serialized_origin);
    void remove_accessed_since(UnixDateTime);
    u64 size_accessed_since(UnixDateTime) const;

    static constexpr u64 quota_in_bytes = 10ull * 1024 * 1024 * 1024;
    static constexpr u64 transient_quota_in_bytes = 512ull * 1024 * 1024;

private:
    struct Entry {
        u64 id { 0 };
        String storage_key;
        u64 parent { 0 };
        String name;
        Kind kind { Kind::File };
        u64 size { 0 };
        i64 modified_ms { 0 };
        i64 last_access_s { 0 };
    };

    enum class LockType : u8 {
        Exclusive,
        Shared,
    };

    struct Lock {
        LockType type { LockType::Shared };
        u8 shared_kind { 0 };
        size_t count { 0 };
    };

    struct Writer {
        u64 owner { 0 };
        u64 entry { 0 };
        ByteString swap;
        u64 size { 0 };
        bool exclusive { false };
    };

    struct AccessHandle {
        u64 owner { 0 };
        u64 entry { 0 };
        bool read_only { false };
        u8 lock_kind { 0 };
    };

    FileSystemStore(NonnullRefPtr<Database::Database>, NonnullOwnPtr<Contents>, u64 quota);

    ErrorOr<void> load();

    Optional<u64> root_of(String const& storage_key, bool create);
    Status resolve(String const& storage_key, Vector<String> const& path, u64& entry, bool create_root);
    Optional<u64> child_of(u64 parent, String const& name) const;
    ErrorOr<u64> insert_entry(String const& storage_key, u64 parent, String const& name, Kind);
    void remove_entry_recursively(u64 id);
    void set_size(Entry&, u64 size);
    void touch(String const& storage_key);
    u64 quota_left(String const& storage_key, u64 other_usage) const;
    bool is_locked(u64 entry) const;
    bool subtree_is_locked(u64 entry) const;
    Status take_lock(u64 entry, LockType, u8 shared_kind);
    void release_lock(u64 entry);
    void remove_storage_key(String const& storage_key);

    Writer* writer_of(u64 owner, u64 id);
    AccessHandle* access_handle_of(u64 owner, u64 id);
    void close_writer(u64 id, bool commit);

    NonnullRefPtr<Database::Database> m_database;
    NonnullOwnPtr<Contents> m_contents;
    u64 m_quota { quota_in_bytes };
    u64 m_next_entry_id { 1 };

    struct Statements {
        size_t insert { 0 };
        size_t update_size { 0 };
        size_t update_place { 0 };
        size_t remove { 0 };
        size_t touch { 0 };
        size_t select_all { 0 };
    };
    Statements m_statements;

    HashMap<u64, Entry> m_entries;
    HashMap<u64, HashMap<String, u64>> m_children;
    HashMap<String, u64> m_roots;
    HashMap<String, u64> m_usage;
    HashMap<u64, Lock> m_locks;
    HashMap<u64, Writer> m_writers;
    HashMap<u64, AccessHandle> m_access_handles;
    u64 m_next_handle_id { 1 };
    u64 m_next_swap_id { 1 };
};

}
