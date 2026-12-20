/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/ByteReader.h>
#include <AK/LexicalPath.h>
#include <LibCore/Directory.h>
#include <LibCore/File.h>
#include <LibCore/System.h>
#include <LibCrypto/Hash/Hash.h>
#include <LibWebView/ExtensionNetRequest.h>
#include <LibWebView/Extensions.h>

// The compiled rules of the last start, which the next start takes as they are while nothing they came from changed,
// as Chrome keeps the indexed rulesets on disk: reading tens of thousands of rules again would hold up the start.
namespace WebView {

static constexpr auto cache_magic = "DNRC"sv;
// NB: A change to the compiled format or to how rules are read must change this, so an old cache is not taken.
static constexpr auto cache_format = "dumango-dnr-1"sv;
static constexpr size_t digest_size = 32;
static constexpr size_t maximum_cache_size = 256 * MiB;

static ByteBuffer sha256(ReadonlyBytes bytes)
{
    auto digest = Crypto::Hash::digest(Crypto::Hash::HashKind::SHA256, bytes);
    return MUST(ByteBuffer::copy(digest.bytes()));
}

// NB: Two compiled sets are kept, because an extension often sets the same session rules on every start, so a start
//     goes through the rules without them and then the rules with them.
ByteString ExtensionNetRequest::cache_path(bool previous) const
{
    return LexicalPath::join(m_storage_directory, previous ? "declarativeNetRequest.previous.cache"sv : "declarativeNetRequest.cache"sv).string();
}

static constexpr size_t cache_header_size = cache_magic.length() + digest_size * 2;

static Optional<ByteBuffer> read_cache_header(ByteString const& path)
{
    auto file = Core::File::open(path, Core::File::OpenMode::Read);
    if (file.is_error())
        return {};
    auto header = ByteBuffer::create_uninitialized(cache_header_size);
    if (header.is_error() || file.value()->read_until_filled(header.value().bytes()).is_error())
        return {};
    return header.release_value();
}

Optional<ByteBuffer> ExtensionNetRequest::cache_key(Vector<InstalledExtension const*> const& extensions)
{
    StringBuilder builder;
    builder.append(cache_format);
    for (auto const* extension : extensions) {
        // NB: The files of a folder change without a new version, so its rules are always read again.
        if (extension->unpacked_path.has_value())
            return {};
        auto& extension_state = state(extension->id);
        builder.appendff("\n{}\n{}\n{}\n{}\n", extension->id, extension->manifest.version, extension->installed_at.milliseconds_since_epoch(), extension->manifest.has_permission("declarativeNetRequest"sv));
        for (auto const& host : extension->manifest.host_permissions)
            builder.appendff("{}\t", host);
        for (auto const& ruleset : enabled_rulesets(extension->id, extension_state)) {
            builder.appendff("\nruleset {}:", ruleset);
            if (auto disabled = extension_state.disabled_static_rules.get(ruleset); disabled.has_value()) {
                for (auto id : *disabled)
                    builder.appendff("{},", id);
            }
        }
        for (auto const* list : { &extension_state.dynamic_rules, &extension_state.session_rules }) {
            builder.append("\nrules:"sv);
            for (auto const& stored : *list)
                builder.append(stored.json.serialized());
        }
    }
    return sha256(builder.string_view().bytes());
}

Optional<Core::AnonymousBuffer> ExtensionNetRequest::read_cache(ReadonlyBytes key) const
{
    if (m_storage_directory.is_empty())
        return {};
    for (auto previous : { false, true }) {
        auto path = cache_path(previous);
        // NB: The key is checked before the rules are read, so the other set costs only a few bytes.
        auto header = read_cache_header(path);
        if (!header.has_value() || header->bytes().slice(0, cache_magic.length()) != cache_magic.bytes() || header->bytes().slice(cache_magic.length(), digest_size) != key)
            continue;
        auto file = Core::File::open(path, Core::File::OpenMode::Read);
        if (file.is_error())
            return {};
        auto contents = file.value()->read_until_eof();
        if (contents.is_error())
            return {};
        auto bytes = contents.value().bytes();
        if (bytes.size() <= cache_header_size || bytes.size() > maximum_cache_size || bytes.slice(0, cache_header_size) != header->bytes())
            return {};
        auto rules = bytes.slice(cache_header_size);
        auto digest = sha256(rules);
        if (bytes.slice(cache_magic.length() + digest_size, digest_size) != digest.bytes())
            return {};
        auto buffer = Core::AnonymousBuffer::create_with_size(rules.size());
        if (buffer.is_error())
            return {};
        memcpy(buffer.value().data<u8>(), rules.data(), rules.size());
        return buffer.release_value();
    }
    return {};
}

void ExtensionNetRequest::write_cache(ReadonlyBytes key, ReadonlyBytes rules) const
{
    if (m_storage_directory.is_empty())
        return;
    auto path = cache_path(false);
    if (rules.is_empty()) {
        (void)Core::System::unlink(path);
        (void)Core::System::unlink(cache_path(true));
        return;
    }
    auto write = [&]() -> ErrorOr<void> {
        TRY(Core::Directory::create(m_storage_directory, Core::Directory::CreateDirectories::Yes, 0700));
        if (auto header = read_cache_header(path); header.has_value() && header->bytes().slice(cache_magic.length(), digest_size) != key)
            TRY(Core::System::rename(path, cache_path(true)));
        auto temporary_path = ByteString::formatted("{}.new", path);
        {
            auto file = TRY(Core::File::open(temporary_path, Core::File::OpenMode::Write | Core::File::OpenMode::Truncate, 0600));
            TRY(file->write_until_depleted(cache_magic.bytes()));
            TRY(file->write_until_depleted(key));
            auto digest = sha256(rules);
            TRY(file->write_until_depleted(digest.bytes()));
            TRY(file->write_until_depleted(rules));
        }
        TRY(Core::System::rename(temporary_path, path));
        return {};
    };
    if (auto result = write(); result.is_error())
        dbgln("declarativeNetRequest: cannot keep the compiled rules: {}", result.error());
}

}
