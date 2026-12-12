/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/ByteString.h>
#include <AK/Function.h>
#include <AK/HashTable.h>
#include <AK/Optional.h>
#include <AK/String.h>
#include <AK/Time.h>
#include <AK/Vector.h>
#include <AK/kmalloc.h>
#include <LibGfx/Point.h>
#include <LibWebView/Forward.h>
#include <LibWebView/ProfileKey.h>

namespace WebView {

// A saved sign-in: the account of a site and its password, which never leaves the store unsealed but to be filled in.
struct SavedLogin {
    String id;
    // The origin of the page that signed in, such as https://example.com.
    String origin;
    String username;
    ByteBuffer sealed_password;
    UnixDateTime created_at;
    UnixDateTime changed_at;
    Optional<UnixDateTime> last_used_at;
};

// What the user is asked by the password manager: to save or update the password a site was just signed in with, which
// saved account to fill in, or the master password that unlocks them.
enum class PasswordPromptKind : u8 {
    Save,
    Update,
    Choose,
    Unlock,
    // The PIN of a security key, which the site wants the user verified with.
    SecurityKeyPin,
    // A one-time offer to protect the saved passwords with a master password, as their key lies in a file only.
    OfferMasterPassword,
    // A strong password for a field that asks for a new one, which the request carries as its username.
    SuggestPassword,
    // A saved address for the focused field's form, whose labels the request carries as its accounts.
    ChooseAddress,
    // A notice to plug in and touch the security key the site asks, with a button to stop; the browser closes it when
    // the key answers.
    TouchSecurityKey,
    // A notice that the password the browser suggested was saved for the site, with the account the request carries.
    PasswordSaved,
};

struct PasswordPromptRequest {
    PasswordPromptKind kind { PasswordPromptKind::Save };
    String site;
    String username;
    // For Save and Update, the password the site was signed in with, which the user may look at and correct.
    String secret;
    Vector<String> accounts;
    // Where the list of accounts opens, below the focused field.
    Gfx::IntPoint position;
    // Whether the master password the user entered before was wrong.
    bool retry { false };
};

// For Save, choice 0 saves and 1 never saves for the site; for Update, choice 0 updates; for Choose, the choice is the
// account; for Unlock, choice 0 comes with the master password as text. No choice declines. Saving and updating answer
// with the account's name as text and the password as secret, as the user may have corrected them.
struct PasswordPromptAnswer {
    Optional<u32> choice;
    String text;
    String secret;
};
using PasswordPromptCallback = Function<void(PasswordPromptAnswer)>;

// A sign-in as another device has it, which a sync brings here. Without a password, the sign-in was removed there.
struct SyncedLoginChange {
    String origin;
    String username;
    Optional<String> password;
    UnixDateTime created_at;
    UnixDateTime changed_at;
};

// The browser's password manager. It keeps the sign-ins of a profile in Passwords.json, each password sealed with
// AES-256-GCM with the profile's password key (see ProfileKey), and the sites the user never wants it to save for.
class WEBVIEW_API PasswordStore {
public:
    AK_ALLOC_WITH_KMALLOC;

    static ErrorOr<PasswordStore> create(ByteString directory, ProfileKey::UseSystemKeystore = ProfileKey::UseSystemKeystore::No, Optional<MasterPassword const&> = {});

    ProfileKey& profile_key() { return m_profile_key; }
    ProfileKey const& profile_key() const { return m_profile_key; }

    Vector<SavedLogin> const& logins() const { return m_logins; }
    // The sign-ins of the origin, most recently used first.
    Vector<SavedLogin const*> logins_for(StringView origin) const;
    SavedLogin const* find(StringView id) const;

    enum class SaveResult : u8 {
        Saved,
        Updated,
        Unchanged,
    };
    // What saving the sign-in would do, without doing it.
    ErrorOr<SaveResult> would_save(StringView origin, StringView username, StringView password) const;
    ErrorOr<SaveResult> save(String origin, String username, StringView password);

    ErrorOr<String> password(StringView id) const;
    void did_use(StringView id);
    bool remove(StringView id);
    // Changes the account's name, and its password unless that is empty.
    ErrorOr<void> edit(StringView id, String username, StringView password);

    bool is_never_saved(StringView origin) const { return m_never_saved_origins.contains(origin); }
    HashTable<String> const& never_saved_origins() const { return m_never_saved_origins; }
    void set_never_saved(String origin, bool never_saved);

    // Takes over what a sync brings from the other devices, and writes the file once.
    ErrorOr<void> apply_sync(Vector<SyncedLoginChange> const&, Vector<String> const& never_saved_added, Vector<String> const& never_saved_removed);

private:
    PasswordStore(ByteString directory, ProfileKey);

    SavedLogin* find_mutable(StringView origin, StringView username);

    void load();
    void persist() const;

    ByteString m_directory;
    ProfileKey m_profile_key;
    Vector<SavedLogin> m_logins;
    HashTable<String> m_never_saved_origins;
};

}
