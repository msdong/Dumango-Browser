/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/HashTable.h>
#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/JsonValue.h>
#include <AK/LexicalPath.h>
#include <AK/RefCounted.h>
#include <LibCRLite/FilterSet.h>
#include <LibCore/DirIterator.h>
#include <LibCore/File.h>
#include <LibCore/System.h>
#include <LibFileSystem/FileSystem.h>
#include <LibWebView/BackgroundFetch.h>
#include <LibWebView/CRLiteRecords.h>
#include <LibWebView/CRLiteUpdate.h>
#include <LibWebView/ContentSignature.h>

namespace WebView::CRLiteUpdate {

static constexpr auto changeset_url = "https://firefox.settings.services.mozilla.com/v1/buckets/security-state/collections/cert-revocations/changeset?_expected=0"sv;
static constexpr auto attachments_url = "https://firefox-settings-attachments.cdn.mozilla.net/"sv;
static constexpr auto signer_chain_prefix = "https://content-signature-2.cdn.mozilla.net/"sv;
static constexpr auto check_interval = AK::Duration::from_seconds(6 * 60 * 60);
static constexpr size_t maximum_changeset_size = 4 * MiB;
static constexpr size_t maximum_chain_size = 64 * KiB;
// NB: Mozilla's attachment server answers 406 to a user agent that names Chrome, as the browser's does for web
//     compatibility, so these requests name no browser at all.
static constexpr auto neutral_user_agent = "Mozilla/5.0"sv;

ByteString directory_in_profile(StringView profile_data_directory)
{
    return LexicalPath::join(profile_data_directory, "CRLite"sv).string();
}

Optional<ByteString> current_filters(StringView profile_data_directory)
{
    auto directory = directory_in_profile(profile_data_directory);
    auto manifest = CRLite::read_manifest(directory);
    if (manifest.is_error() || !manifest.value().is_fresh())
        return {};
    return directory;
}

struct Update : RefCounted<Update> {
    ByteString directory;
    CRLite::Manifest manifest;
    Vector<CRLiteRecords::Filter> missing;
};

static ErrorOr<void> store_filter(StringView directory, StringView hash, ReadonlyBytes bytes)
{
    auto path = CRLite::filter_path(directory, hash);
    auto temporary_path = ByteString::formatted("{}.new", path);
    {
        auto file = TRY(Core::File::open(temporary_path, Core::File::OpenMode::Write | Core::File::OpenMode::Truncate, 0600));
        TRY(file->write_until_depleted(bytes));
    }
    TRY(Core::System::rename(temporary_path, path));
    return {};
}

// NB: Filters a network service still maps cannot be removed on Windows; they go at a later update.
static void remove_unlisted_filters(Update const& update)
{
    HashTable<ByteString> listed;
    for (auto const& hash : update.manifest.hashes)
        listed.set(ByteString::formatted("{}.filter", hash));
    Core::DirIterator iterator(update.directory, Core::DirIterator::SkipDots);
    while (iterator.has_next()) {
        auto name = iterator.next_path();
        if ((name.ends_with(".filter"sv) || name.ends_with(".filter.new"sv)) && !listed.contains(name))
            (void)Core::System::unlink(LexicalPath::join(update.directory, name).string());
    }
}

static void fetch_next(NonnullRefPtr<Update> update)
{
    if (update->missing.is_empty()) {
        if (auto result = CRLite::write_manifest(update->directory, update->manifest); result.is_error()) {
            dbgln("CRLite: The list of filters could not be stored: {}", result.error());
            return;
        }
        remove_unlisted_filters(*update);
        return;
    }
    auto filter = update->missing.take_first();
    auto url = ByteString::formatted("{}{}", attachments_url, filter.location);
    fetch_in_background(url, filter.size, [update = move(update), filter = move(filter)](Optional<ByteBuffer> bytes) mutable {
        if (!bytes.has_value() || bytes->size() != filter.size || !CRLiteRecords::hash_matches(*bytes, filter.hash) || !CRLite::is_valid_filter(*bytes)) {
            dbgln("CRLite: The filter {} was not fetched or does not match its signed hash", filter.location);
            return;
        }
        if (auto result = store_filter(update->directory, filter.hash, *bytes); result.is_error()) {
            dbgln("CRLite: The filter could not be stored: {}", result.error());
            return;
        }
        fetch_next(move(update));
    }, neutral_user_agent);
}

static void apply(ByteString directory, ByteBuffer const& changeset, ByteBuffer const& chain, StringView signature)
{
    auto payload = CRLite::signed_payload(changeset);
    if (payload.is_error())
        return;
    if (auto verified = ContentSignature::verify(payload.value(), signature, chain, ContentSignature::revocation_signer); verified.is_error()) {
        dbgln("CRLite: The list of filters was refused: {}", verified.error());
        return;
    }
    auto selection = CRLiteRecords::select(changeset);
    if (selection.is_error()) {
        dbgln("CRLite: The list of filters is not usable: {}", selection.error());
        return;
    }
    // A collection older than the one the profile has, though signed, never replaces it: an attacker could otherwise
    // hand back old filters that lack revocations made since.
    auto kept = CRLite::read_manifest(directory);
    if (!kept.is_error() && selection.value().collection_timestamp < kept.value().collection_timestamp)
        return;

    auto update = adopt_ref(*new Update);
    update->directory = move(directory);
    update->manifest = { selection.value().newest, selection.value().collection_timestamp, {} };
    for (auto& filter : selection.value().filters) {
        update->manifest.hashes.append(filter.hash);
        if (!FileSystem::exists(CRLite::filter_path(update->directory, filter.hash)))
            update->missing.append(move(filter));
    }
    fetch_next(move(update));
}

void update(StringView profile_data_directory)
{
    auto directory = directory_in_profile(profile_data_directory);
    if (auto result = Core::System::mkdir(directory, 0700); result.is_error() && result.error().code() != EEXIST)
        return;
    // NB: The list is written at every successful check, so its age says when the last one was.
    if (auto status = Core::System::stat(LexicalPath::join(directory, "filters.list"sv).string()); !status.is_error() && UnixDateTime::now() - UnixDateTime::from_seconds_since_epoch(status.value().st_mtime) < check_interval)
        return;

    fetch_in_background(changeset_url, maximum_changeset_size, [directory = move(directory)](Optional<ByteBuffer> changeset) mutable {
        if (!changeset.has_value())
            return;
        auto signature = CRLiteRecords::signature_of(*changeset);
        if (signature.is_error() || !signature.value().chain_url.starts_with(signer_chain_prefix)) {
            dbgln("CRLite: The list of filters carries no usable signature");
            return;
        }
        auto chain_url = signature.value().chain_url;
        fetch_in_background(chain_url, maximum_chain_size, [directory = move(directory), changeset = changeset.release_value(), signature = signature.release_value()](Optional<ByteBuffer> chain) mutable {
            if (chain.has_value())
                apply(move(directory), changeset, *chain, signature.signature);
        }, neutral_user_agent);
    }, neutral_user_agent);
}

}
