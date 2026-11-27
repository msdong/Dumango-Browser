/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/LexicalPath.h>
#include <LibCore/File.h>
#include <LibCore/StandardPaths.h>
#include <LibCore/System.h>
#include <LibFileSystem/FileSystem.h>
#include <LibTest/TestCase.h>
#include <LibWebView/PasskeyStore.h>
#include <LibWebView/PasswordStore.h>

static ByteString store_directory()
{
    return LexicalPath::join(Core::StandardPaths::tempfile_directory(), ByteString::formatted("test-password-store-{}", Core::System::getpid())).string();
}

static void remove_store_directory()
{
    if (FileSystem::exists(store_directory()))
        MUST(FileSystem::remove(store_directory(), FileSystem::RecursionMode::Allowed));
}

static ByteBuffer file_contents(StringView name)
{
    auto file = MUST(Core::File::open(LexicalPath::join(store_directory(), name).string(), Core::File::OpenMode::Read));
    return MUST(file->read_until_eof());
}

TEST_CASE(a_sign_in_is_saved_updated_and_kept_sealed)
{
    remove_store_directory();
    {
        auto store = MUST(WebView::PasswordStore::create(store_directory()));
        EXPECT_EQ(MUST(store.save("https://example.com"_string, "anna"_string, "erstes Passwort"sv)), WebView::PasswordStore::SaveResult::Saved);
        EXPECT_EQ(MUST(store.save("https://example.com"_string, "anna"_string, "erstes Passwort"sv)), WebView::PasswordStore::SaveResult::Unchanged);
        EXPECT_EQ(MUST(store.save("https://example.com"_string, "anna"_string, "zweites Passwort"sv)), WebView::PasswordStore::SaveResult::Updated);
        EXPECT_EQ(MUST(store.save("https://example.com"_string, "ben"_string, "Passwort von Ben"sv)), WebView::PasswordStore::SaveResult::Saved);
        MUST(store.save("https://example.org"_string, "anna"_string, "anderswo"sv));
        store.set_never_saved("https://example.net"_string, true);
    }

    // The passwords are nowhere in the file.
    auto json = file_contents("Passwords.json"sv);
    EXPECT(!StringView { json.bytes() }.contains("Passwort"sv));

    auto store = MUST(WebView::PasswordStore::create(store_directory()));
    EXPECT_EQ(store.logins().size(), 3uz);
    auto logins = store.logins_for("https://example.com"sv);
    EXPECT_EQ(logins.size(), 2uz);
    for (auto const* login : logins) {
        auto password = MUST(store.password(login->id));
        EXPECT_EQ(password, login->username == "anna"sv ? "zweites Passwort"sv : "Passwort von Ben"sv);
    }
    EXPECT(store.is_never_saved("https://example.net"sv));
    EXPECT(!store.is_never_saved("https://example.com"sv));

    // The sign-in used last comes first.
    auto ben = logins[0]->username == "ben"sv ? logins[0]->id : logins[1]->id;
    store.did_use(ben);
    EXPECT_EQ(store.logins_for("https://example.com"sv)[0]->id, ben);

    EXPECT(store.remove(ben));
    EXPECT_EQ(store.logins_for("https://example.com"sv).size(), 1uz);
    remove_store_directory();
}

TEST_CASE(the_master_password_seals_the_keys_and_unlocks_them)
{
    remove_store_directory();
    String login_id;
    ByteBuffer credential_id;
    {
        auto master_password = WebView::MasterPassword::load(store_directory());
        EXPECT(!master_password.is_set());
        auto passwords = MUST(WebView::PasswordStore::create(store_directory(), WebView::ProfileKey::UseSystemKeystore::No, master_password));
        auto passkeys = MUST(WebView::PasskeyStore::create(store_directory(), WebView::ProfileKey::UseSystemKeystore::No, master_password));
        EXPECT(passwords.profile_key().protection() == WebView::ProfileKey::Protection::File);
        MUST(passwords.save("https://example.com"_string, "anna"_string, "geheim"sv));
        login_id = passwords.logins()[0].id;
        auto client_data_hash = MUST(ByteBuffer::create_zeroed(32));
        credential_id = MUST(passkeys.make_credential("example.com"_string, MUST(ByteBuffer::copy("a"sv.bytes())), "a"_string, "A"_string, client_data_hash)).credential_id;

        EXPECT(master_password.set("kurz"sv).is_error());
        MUST(master_password.set("ein langes Master-Passwort"sv));
        MUST(passwords.profile_key().master_password_changed(master_password));
        MUST(passkeys.profile_key().master_password_changed(master_password));
        EXPECT(passwords.profile_key().protection() == WebView::ProfileKey::Protection::MasterPassword);
        // The key file holds the key only sealed.
        EXPECT(file_contents("Passwords.key"sv).size() > 32);
    }

    auto master_password = WebView::MasterPassword::load(store_directory());
    EXPECT(master_password.is_set());
    EXPECT(!master_password.is_unlocked());
    auto passwords = MUST(WebView::PasswordStore::create(store_directory(), WebView::ProfileKey::UseSystemKeystore::No, master_password));
    auto passkeys = MUST(WebView::PasskeyStore::create(store_directory(), WebView::ProfileKey::UseSystemKeystore::No, master_password));
    EXPECT(passwords.profile_key().is_locked());
    EXPECT(passwords.password(login_id).is_error());

    EXPECT(!MUST(master_password.unlock("falsch, ganz falsch"sv)));
    EXPECT(MUST(master_password.unlock("ein langes Master-Passwort"sv)));
    MUST(passwords.profile_key().unlock(master_password));
    MUST(passkeys.profile_key().unlock(master_password));
    EXPECT_EQ(MUST(passwords.password(login_id)), "geheim"sv);
    auto client_data_hash = MUST(ByteBuffer::create_zeroed(32));
    EXPECT(!passkeys.get_assertion(credential_id, "example.com"sv, client_data_hash).is_error());

    // Without the master password, the key is back in a plain file.
    MUST(master_password.remove());
    MUST(passwords.profile_key().master_password_changed(master_password));
    EXPECT_EQ(file_contents("Passwords.key"sv).size(), 32uz);
    EXPECT(!FileSystem::exists(LexicalPath::join(store_directory(), "MasterPassword.json"sv).string()));

    auto reopened = MUST(WebView::PasswordStore::create(store_directory(), WebView::ProfileKey::UseSystemKeystore::No, WebView::MasterPassword::load(store_directory())));
    EXPECT_EQ(MUST(reopened.password(login_id)), "geheim"sv);
    remove_store_directory();
}
