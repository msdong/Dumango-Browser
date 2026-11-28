/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/LexicalPath.h>
#include <LibCore/StandardPaths.h>
#include <LibCore/System.h>
#include <LibCrypto/Hash/Hash.h>
#include <LibCrypto/PK/EC.h>
#include <LibFileSystem/FileSystem.h>
#include <LibTest/TestCase.h>
#include <LibWebView/PasskeyStore.h>
#include <LibWebView/SystemKeystore.h>

static ByteString store_directory()
{
    return LexicalPath::join(Core::StandardPaths::tempfile_directory(), ByteString::formatted("test-passkey-store-{}", Core::System::getpid())).string();
}

static void remove_store_directory()
{
    if (FileSystem::exists(store_directory()))
        MUST(FileSystem::remove(store_directory(), FileSystem::RecursionMode::Allowed));
}

static ByteBuffer const& client_data_hash()
{
    static auto const hash = [] {
        auto digest = Crypto::Hash::digest(Crypto::Hash::HashKind::SHA256, "{\"type\":\"webauthn.get\"}"sv.bytes());
        return MUST(ByteBuffer::copy(digest.bytes()));
    }();
    return hash;
}

// The r and s of a DER-encoded ECDSA signature, each as 32 bytes.
static Optional<ByteBuffer> integer_from_der(ReadonlyBytes& der)
{
    if (der.size() < 2 || der[0] != 0x02)
        return {};
    size_t length = der[1];
    auto value = der.slice(2, length);
    der = der.slice(2 + length);
    while (value.size() > 32 && value[0] == 0)
        value = value.slice(1);
    auto result = MUST(ByteBuffer::create_zeroed(32));
    result.overwrite(32 - value.size(), value.data(), value.size());
    return result;
}

static bool signature_is_valid(ReadonlyBytes spki, ReadonlyBytes authenticator_data, ReadonlyBytes signature)
{
    auto x = spki.slice(spki.size() - 64, 32);
    auto y = spki.slice(spki.size() - 32, 32);

    ByteBuffer signed_data;
    signed_data.append(authenticator_data);
    signed_data.append(client_data_hash());
    auto digest = Crypto::Hash::digest(Crypto::Hash::HashKind::SHA256, signed_data);

    if (signature.size() < 2 || signature[0] != 0x30)
        return false;
    auto rest = signature.slice(2);
    auto r = integer_from_der(rest);
    auto s = integer_from_der(rest);
    if (!r.has_value() || !s.has_value())
        return false;
    return MUST(Crypto::PK::ecdsa_verify(x, y, digest.bytes(), *r, *s));
}

TEST_CASE(a_passkey_signs_assertions_the_public_key_verifies)
{
    remove_store_directory();
    auto store = MUST(WebView::PasskeyStore::create(store_directory()));

    auto user_handle = MUST(ByteBuffer::copy("user-1"sv.bytes()));
    auto registration = MUST(store.make_credential("example.com"_string, user_handle, "erika@example.com"_string, "Erika"_string, client_data_hash()));
    EXPECT_EQ(registration.credential_id.size(), 32uz);
    EXPECT_EQ(registration.public_key_spki.size(), 91uz);
    // rpIdHash, flags with user present and attested credential data, and a zero counter. The user confirmed, but no
    // system checked who the user is, so the user is not verified.
    auto rp_id_hash = Crypto::Hash::digest(Crypto::Hash::HashKind::SHA256, "example.com"sv.bytes());
    EXPECT(registration.authenticator_data.bytes().slice(0, 32) == rp_id_hash.bytes());
    EXPECT_EQ(registration.authenticator_data[32], 0x41);
    // A CBOR map of three entries whose first key is "fmt".
    EXPECT_EQ(registration.attestation_object[0], 0xa3);
    EXPECT(registration.attestation_object.bytes().slice(1, 4) == "cfmt"sv.bytes());

    auto assertion = MUST(store.get_assertion(registration.credential_id, "example.com"sv, client_data_hash()));
    EXPECT(assertion.user_handle == user_handle);
    EXPECT_EQ(assertion.authenticator_data.size(), 37uz);
    EXPECT_EQ(assertion.authenticator_data[32], 0x01);
    EXPECT(signature_is_valid(registration.public_key_spki, assertion.authenticator_data, assertion.signature));

    // Only after a check by the system is the user verified too.
    auto verified = MUST(store.get_assertion(registration.credential_id, "example.com"sv, client_data_hash(), WebView::PasskeyStore::UserVerified::Yes));
    EXPECT_EQ(verified.authenticator_data[32], 0x05);
    EXPECT(signature_is_valid(registration.public_key_spki, verified.authenticator_data, verified.signature));

    // A passkey is only good for its own site.
    EXPECT(store.get_assertion(registration.credential_id, "example.org"sv, client_data_hash()).is_error());

    remove_store_directory();
}

TEST_CASE(passkeys_survive_a_restart_and_can_be_removed)
{
    remove_store_directory();
    ByteBuffer credential_id;
    ByteBuffer spki;
    {
        auto store = MUST(WebView::PasskeyStore::create(store_directory()));
        auto registration = MUST(store.make_credential("example.com"_string, MUST(ByteBuffer::copy("a"sv.bytes())), "a"_string, "A"_string, client_data_hash()));
        credential_id = registration.credential_id;
        spki = registration.public_key_spki;
        MUST(store.make_credential("example.com"_string, MUST(ByteBuffer::copy("b"sv.bytes())), "b"_string, "B"_string, client_data_hash()));
        // A new passkey for the same account replaces the old one.
        MUST(store.make_credential("other.example"_string, MUST(ByteBuffer::copy("a"sv.bytes())), "a"_string, "A"_string, client_data_hash()));
        MUST(store.make_credential("other.example"_string, MUST(ByteBuffer::copy("a"sv.bytes())), "a"_string, "A"_string, client_data_hash()));
        EXPECT_EQ(store.passkeys().size(), 3uz);
    }

    auto store = MUST(WebView::PasskeyStore::create(store_directory()));
    EXPECT_EQ(store.passkeys().size(), 3uz);
    EXPECT_EQ(store.passkeys_for("example.com"sv).size(), 2uz);
    EXPECT_EQ(store.passkeys_for("example.com"sv, { credential_id }).size(), 1uz);

    // The private key was sealed with the key kept beside the store, and still signs.
    auto assertion = MUST(store.get_assertion(credential_id, "example.com"sv, client_data_hash()));
    EXPECT(signature_is_valid(spki, assertion.authenticator_data, assertion.signature));

    EXPECT(store.remove(credential_id));
    EXPECT(!store.remove(credential_id));
    EXPECT_EQ(MUST(WebView::PasskeyStore::create(store_directory())).passkeys_for("example.com"sv).size(), 1uz);

    remove_store_directory();
}

// The system keystore is the user's own, so this runs only when asked for, as on a developer's machine:
// DUMANGO_TEST_SYSTEM_KEYSTORE=1 TestLibWebView
TEST_CASE(a_secret_round_trips_through_the_system_keystore)
{
    if (!getenv("DUMANGO_TEST_SYSTEM_KEYSTORE"))
        return;
    EXPECT(WebView::SystemKeystore::is_available());

    auto profile = ByteString::formatted("test-{}", Core::System::getpid());
    auto secret = MUST(ByteBuffer::copy("keystore test secret"sv.bytes()));
    MUST(WebView::SystemKeystore::store_secret("test"sv, profile, "Dumango Browser: test"sv, secret));
    auto loaded = MUST(WebView::SystemKeystore::load_secret("test"sv, profile));
    EXPECT(loaded.has_value() && *loaded == secret);

    MUST(WebView::SystemKeystore::remove_secret("test"sv, profile));
    EXPECT(!MUST(WebView::SystemKeystore::load_secret("test"sv, profile)).has_value());
}

TEST_CASE(the_key_moves_from_its_file_into_the_system_keystore)
{
    if (!getenv("DUMANGO_TEST_SYSTEM_KEYSTORE") || !WebView::SystemKeystore::is_available())
        return;

    remove_store_directory();
    ByteBuffer credential_id;
    {
        auto store = MUST(WebView::PasskeyStore::create(store_directory()));
        credential_id = MUST(store.make_credential("example.com"_string, MUST(ByteBuffer::copy("a"sv.bytes())), "a"_string, "A"_string, client_data_hash())).credential_id;
        EXPECT(FileSystem::exists(LexicalPath::join(store_directory(), "Passkeys.key"sv).string()));
    }

    auto store = MUST(WebView::PasskeyStore::create(store_directory(), WebView::PasskeyStore::UseSystemKeystore::Yes));
    EXPECT(store.profile_key().protection() == WebView::ProfileKey::Protection::SystemKeystore);
    EXPECT(!FileSystem::exists(LexicalPath::join(store_directory(), "Passkeys.key"sv).string()));
    EXPECT(!store.get_assertion(credential_id, "example.com"sv, client_data_hash()).is_error());

    MUST(WebView::SystemKeystore::remove_secret("passkeys"sv, store_directory()));
    remove_store_directory();
}
