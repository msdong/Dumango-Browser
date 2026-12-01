/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteString.h>
#include <AK/Function.h>
#include <AK/JsonObject.h>
#include <AK/OwnPtr.h>
#include <AK/RefCounted.h>
#include <AK/RefPtr.h>
#include <AK/Time.h>
#include <LibCore/Forward.h>
#include <LibWebView/Forward.h>
#include <LibWebView/Sync.h>
#include <LibWebView/SyncTransport.h>

namespace WebView {

// The bookmarks as the UI keeps them, with a revision that changes whenever they do.
struct BookmarksForSync {
    JsonArray items;
    u32 revision { 0 };
};

// Keeps a profile in sync with its other devices: when it starts, at the interval the user chose, and when asked to.
// Before a sync changes anything on this device, the files it changes are copied to SyncBackups in the profile.
class WEBVIEW_API SyncService {
public:
    AK_ALLOC_WITH_KMALLOC;

    static NonnullOwnPtr<SyncService> create(ByteString config_directory, ByteString data_directory);
    ~SyncService();

    // Called whenever the status of the sync changes, for the settings to show it.
    Function<void()> on_status_changed;

    JsonObject status() const;

    // Sets the sync up from what the user entered in the settings: where it goes, the sync password, and what is synced.
    void set_up(JsonObject const& request, Function<void(Optional<String> error)> on_done);
    void change_options(JsonObject const& request);
    void sync_now();
    // Turns the sync off on this device. Nothing of the profile and nothing at the sync's place is deleted.
    void turn_off();

    void start();

private:
    SyncService(ByteString config_directory, ByteString data_directory);

    struct Config {
        bool enabled { false };
        String mode;
        ByteString folder;
        String webdav_url;
        String webdav_username;
        String device_id;
        String device_name;
        JsonObject meta;
        HashTable<String> collections;
        u32 interval_minutes { 15 };
    };

    struct Run;
    struct RefCountedIds : RefCounted<RefCountedIds> {
        Vector<String> ids;
    };

    void load();
    void persist_config() const;
    void persist_state() const;
    ErrorOr<void> store_secrets(ReadonlyBytes data_key, StringView webdav_password) const;
    ErrorOr<Optional<JsonObject>> load_secrets() const;
    void forget_secrets() const;
    bool secrets_available() const;

    OwnPtr<Sync::Transport> make_transport(Config const&, StringView webdav_password) const;
    void schedule();
    void set_error(Optional<String>);
    void notify();

    void begin_run();
    void finish_run(Optional<String> error);
    void continue_with_meta(NonnullRefPtr<Run>);
    void continue_with_files(NonnullRefPtr<Run>);
    void read_next_file(NonnullRefPtr<Run>, NonnullRefPtr<RefCountedIds>, size_t index);
    void load_bookmarks(NonnullRefPtr<Run>);
    void merge_and_apply(NonnullRefPtr<Run>);
    void write_own_file(NonnullRefPtr<Run>);

    ErrorOr<void> back_up_profile() const;

    ByteString m_config_directory;
    ByteString m_data_directory;
    Config m_config;

    // What the last sync knew.
    JsonObject m_seen;
    JsonObject m_remote_tags;
    String m_written_digest;
    Optional<UnixDateTime> m_last_sync;
    Optional<String> m_last_error;
    JsonArray m_devices;

    bool m_running { false };
    bool m_run_again { false };
    RefPtr<Core::Timer> m_timer;
    RefPtr<Core::Timer> m_retry_timer;
};

}
