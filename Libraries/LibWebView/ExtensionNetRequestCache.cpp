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

ByteString ExtensionNetRequest::cache_path() const
{
    return LexicalPath::join(m_storage_directory, "declarativeNetRequest.cache"sv).string();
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
    auto file = Core::File::open(cache_path(), Core::File::OpenMode::Read);
    if (file.is_error())
        return {};
    auto contents = file.value()->read_until_eof();
    if (contents.is_error())
        return {};
    auto bytes = contents.value().bytes();
    auto header_size = cache_magic.length() + digest_size * 2;
    if (bytes.size() <= header_size || bytes.size() > maximum_cache_size || bytes.slice(0, cache_magic.length()) != cache_magic.bytes())
        return {};
    if (bytes.slice(cache_magic.length(), digest_size) != key)
        return {};
    auto rules = bytes.slice(header_size);
    auto digest = sha256(rules);
    if (bytes.slice(cache_magic.length() + digest_size, digest_size) != digest.bytes())
        return {};
    auto buffer = Core::AnonymousBuffer::create_with_size(rules.size());
    if (buffer.is_error())
        return {};
    memcpy(buffer.value().data<u8>(), rules.data(), rules.size());
    return buffer.release_value();
}

void ExtensionNetRequest::write_cache(ReadonlyBytes key, ReadonlyBytes rules) const
{
    if (m_storage_directory.is_empty())
        return;
    auto path = cache_path();
    if (rules.is_empty()) {
        (void)Core::System::unlink(path);
        return;
    }
    auto write = [&]() -> ErrorOr<void> {
        TRY(Core::Directory::create(m_storage_directory, Core::Directory::CreateDirectories::Yes, 0700));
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
