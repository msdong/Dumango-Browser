/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Base64.h>
#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/LexicalPath.h>
#include <AK/Memory.h>
#include <AK/QuickSort.h>
#include <AK/Random.h>
#include <AK/ScopeGuard.h>
#include <LibCore/Directory.h>
#include <LibCore/System.h>
#include <LibCrypto/Cipher/AESGCM.h>
#include <LibWebView/PasswordStore.h>
#include <LibWebView/Utilities.h>

namespace WebView {

static constexpr u32 PASSWORD_STORE_VERSION = 1;
static constexpr auto keystore_label = "Dumango Browser: Schlüssel der Passwörter"sv;

ErrorOr<PasswordStore> PasswordStore::create(ByteString directory, ProfileKey::UseSystemKeystore use_system_keystore, Optional<MasterPassword const&> master_password)
{
    if (directory.is_empty())
        return PasswordStore { {}, TRY(ProfileKey::ephemeral()) };

    auto no_master_password = MasterPassword::load({});
    auto profile_key = TRY(ProfileKey::open(directory, "Passwords"sv, keystore_label, use_system_keystore, master_password.has_value() ? *master_password : no_master_password));
    PasswordStore store { move(directory), move(profile_key) };
    store.load();
    return store;
}

PasswordStore::PasswordStore(ByteString directory, ProfileKey profile_key)
    : m_directory(move(directory))
    , m_profile_key(move(profile_key))
{
}

Vector<SavedLogin const*> PasswordStore::logins_for(StringView origin) const
{
    Vector<SavedLogin const*> logins;
    for (auto const& login : m_logins) {
        if (login.origin == origin)
            logins.append(&login);
    }
    quick_sort(logins, [](auto const* a, auto const* b) {
        return a->last_used_at.value_or(a->changed_at) > b->last_used_at.value_or(b->changed_at);
    });
    return logins;
}

SavedLogin const* PasswordStore::find(StringView id) const
{
    return m_logins.first_matching([&](auto const& login) { return login.id == id; }).map([](auto const& login) { return &login; }).value_or(nullptr);
}

SavedLogin* PasswordStore::find_mutable(StringView origin, StringView username)
{
    for (auto& login : m_logins) {
        if (login.origin == origin && login.username == username)
            return &login;
    }
    return nullptr;
}

ErrorOr<PasswordStore::SaveResult> PasswordStore::would_save(StringView origin, StringView username, StringView password) const
{
    auto* existing = const_cast<PasswordStore&>(*this).find_mutable(origin, username);
    if (!existing)
        return SaveResult::Saved;
    auto saved = TRY(this->password(existing->id));
    return saved == password ? SaveResult::Unchanged : SaveResult::Updated;
}

ErrorOr<PasswordStore::SaveResult> PasswordStore::save(String origin, String username, StringView password)
{
    if (m_profile_key.is_locked())
        return Error::from_string_literal("The password store is locked");

    auto result = TRY(would_save(origin, username, password));
    if (result == SaveResult::Unchanged)
        return result;

    auto sealed = TRY(Crypto::Cipher::aes_256_gcm_seal(m_profile_key.key(), password.bytes()));
    auto now = UnixDateTime::now();

    if (auto* existing = find_mutable(origin, username)) {
        existing->sealed_password = move(sealed);
        existing->changed_at = now;
    } else {
        u8 id[16];
        fill_with_random({ id, sizeof(id) });
        SavedLogin login;
        login.id = TRY(encode_base64url({ id, sizeof(id) }, AK::OmitPadding::Yes));
        login.origin = move(origin);
        login.username = move(username);
        login.sealed_password = move(sealed);
        login.created_at = now;
        login.changed_at = now;
        m_logins.append(move(login));
    }
    persist();
    return result;
}

ErrorOr<String> PasswordStore::password(StringView id) const
{
    if (m_profile_key.is_locked())
        return Error::from_string_literal("The password store is locked");
    auto const* login = find(id);
    if (!login)
        return Error::from_string_literal("No such sign-in");

    auto plaintext = TRY(Crypto::Cipher::aes_256_gcm_open(m_profile_key.key(), login->sealed_password));
    ScopeGuard forget_plaintext = [&] { secure_zero(plaintext.data(), plaintext.size()); };
    return String::from_utf8(StringView { plaintext.bytes() });
}

void PasswordStore::did_use(StringView id)
{
    for (auto& login : m_logins) {
        if (login.id == id) {
            login.last_used_at = UnixDateTime::now();
            persist();
            return;
        }
    }
}

bool PasswordStore::remove(StringView id)
{
    if (!m_logins.remove_first_matching([&](auto const& login) { return login.id == id; }))
        return false;
    persist();
    return true;
}

ErrorOr<void> PasswordStore::edit(StringView id, String username, StringView password)
{
    if (m_profile_key.is_locked())
        return Error::from_string_literal("The password store is locked");
    auto index = m_logins.find_first_index_if([&](auto const& login) { return login.id == id; });
    if (!index.has_value())
        return Error::from_string_literal("No such sign-in");
    auto& login = m_logins[*index];
    // NB: Two sign-ins of a site with the same account would be one.
    for (auto const& other : m_logins) {
        if (&other != &login && other.origin == login.origin && other.username == username)
            return Error::from_string_literal("The site has a sign-in with that name already");
    }
    if (!password.is_empty())
        login.sealed_password = TRY(Crypto::Cipher::aes_256_gcm_seal(m_profile_key.key(), password.bytes()));
    login.username = move(username);
    login.changed_at = UnixDateTime::now();
    persist();
    return {};
}

void PasswordStore::set_never_saved(String origin, bool never_saved)
{
    if (never_saved)
        m_never_saved_origins.set(move(origin));
    else
        m_never_saved_origins.remove(origin);
    persist();
}

ErrorOr<void> PasswordStore::apply_sync(Vector<SyncedLoginChange> const& changes, Vector<String> const& never_saved_added, Vector<String> const& never_saved_removed)
{
    if (m_profile_key.is_locked())
        return Error::from_string_literal("The password store is locked");

    for (auto const& change : changes) {
        auto* existing = find_mutable(change.origin, change.username);
        if (!change.password.has_value()) {
            if (existing)
                m_logins.remove_first_matching([&](auto const& login) { return &login == existing; });
            continue;
        }
        auto sealed = TRY(Crypto::Cipher::aes_256_gcm_seal(m_profile_key.key(), change.password->bytes()));
        if (existing) {
            existing->sealed_password = move(sealed);
            existing->created_at = change.created_at;
            existing->changed_at = change.changed_at;
            continue;
        }
        u8 id[16];
        fill_with_random({ id, sizeof(id) });
        SavedLogin login;
        login.id = TRY(encode_base64url({ id, sizeof(id) }, AK::OmitPadding::Yes));
        login.origin = change.origin;
        login.username = change.username;
        login.sealed_password = move(sealed);
        login.created_at = change.created_at;
        login.changed_at = change.changed_at;
        m_logins.append(move(login));
    }
    for (auto const& origin : never_saved_added)
        m_never_saved_origins.set(origin);
    for (auto const& origin : never_saved_removed)
        m_never_saved_origins.remove(origin);
    persist();
    return {};
}

void PasswordStore::load()
{
    auto json = read_json_file(LexicalPath::join(m_directory, "Passwords.json"sv).string());
    if (json.is_error())
        return;

    if (auto logins = json.value().get_array("logins"sv); logins.has_value()) {
        logins->for_each([&](JsonValue const& value) {
            if (!value.is_object())
                return;
            auto const& object = value.as_object();
            auto id = object.get_string("id"sv);
            auto origin = object.get_string("origin"sv);
            auto password = object.get_string("password"sv);
            if (!id.has_value() || !origin.has_value() || !password.has_value())
                return;
            auto sealed_password = decode_base64url(*password);
            if (sealed_password.is_error())
                return;

            SavedLogin login;
            login.id = *id;
            login.origin = *origin;
            login.username = object.get_string("username"sv).value_or(String {});
            login.sealed_password = sealed_password.release_value();
            login.created_at = UnixDateTime::from_milliseconds_since_epoch(object.get_i64("createdAt"sv).value_or(0));
            login.changed_at = UnixDateTime::from_milliseconds_since_epoch(object.get_i64("changedAt"sv).value_or(login.created_at.milliseconds_since_epoch()));
            if (auto last_used_at = object.get_i64("lastUsedAt"sv); last_used_at.has_value())
                login.last_used_at = UnixDateTime::from_milliseconds_since_epoch(*last_used_at);
            m_logins.append(move(login));
        });
    }

    if (auto never_saved = json.value().get_array("neverSaved"sv); never_saved.has_value()) {
        never_saved->for_each([&](JsonValue const& value) {
            if (value.is_string())
                m_never_saved_origins.set(value.as_string());
        });
    }
}

void PasswordStore::persist() const
{
    if (m_directory.is_empty())
        return;

    JsonArray logins;
    for (auto const& login : m_logins) {
        JsonObject object;
        object.set("id"sv, login.id);
        object.set("origin"sv, login.origin);
        object.set("username"sv, login.username);
        object.set("password"sv, MUST(encode_base64url(login.sealed_password, AK::OmitPadding::Yes)));
        object.set("createdAt"sv, login.created_at.milliseconds_since_epoch());
        object.set("changedAt"sv, login.changed_at.milliseconds_since_epoch());
        if (login.last_used_at.has_value())
            object.set("lastUsedAt"sv, login.last_used_at->milliseconds_since_epoch());
        logins.must_append(move(object));
    }

    JsonArray never_saved;
    for (auto const& origin : m_never_saved_origins)
        never_saved.must_append(origin);

    JsonObject json;
    json.set("version"sv, PASSWORD_STORE_VERSION);
    json.set("logins"sv, move(logins));
    json.set("neverSaved"sv, move(never_saved));

    // NB: The sites and accounts are not sealed, so the file is for the user's eyes only.
    auto path = LexicalPath::join(m_directory, "Passwords.json"sv).string();
    if (auto result = Core::Directory::create(LexicalPath { m_directory }, Core::Directory::CreateDirectories::Yes, 0700); result.is_error())
        warnln("Unable to save the passwords: {}", result.error());
    if (auto result = write_json_file(path, json); result.is_error()) {
        warnln("Unable to save the passwords: {}", result.error());
        return;
    }
    (void)Core::System::chmod(path, 0600);
}

}
