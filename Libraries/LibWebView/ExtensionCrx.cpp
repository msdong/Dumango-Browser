/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Base64.h>
#include <AK/StringBuilder.h>
#include <AK/Vector.h>
#include <LibCrypto/Hash/Hash.h>
#include <LibCrypto/PK/SPKI.h>
#include <LibWebView/ExtensionCrx.h>

namespace WebView {

String chrome_extension_id_from_hash_prefix(ReadonlyBytes bytes)
{
    VERIFY(bytes.size() >= 16);
    StringBuilder builder;
    for (size_t i = 0; i < 16; ++i) {
        builder.append(static_cast<char>('a' + (bytes[i] >> 4)));
        builder.append(static_cast<char>('a' + (bytes[i] & 0xF)));
    }
    return MUST(builder.to_string());
}

String chrome_extension_id_from_key(ReadonlyBytes subject_public_key_info)
{
    auto digest = Crypto::Hash::digest(Crypto::Hash::HashKind::SHA256, subject_public_key_info);
    return chrome_extension_id_from_hash_prefix(digest.bytes());
}

String chrome_extension_id_from_path(StringView absolute_path)
{
#ifdef AK_OS_WINDOWS
    // NB: Chrome hashes the path as Windows keeps it, whose case does not matter there.
    auto path = absolute_path.to_ascii_lowercase_string();
    auto digest = Crypto::Hash::digest(Crypto::Hash::HashKind::SHA256, path.bytes());
#else
    auto digest = Crypto::Hash::digest(Crypto::Hash::HashKind::SHA256, absolute_path.bytes());
#endif
    return chrome_extension_id_from_hash_prefix(digest.bytes());
}

Optional<String> chrome_extension_id_from_manifest_key(StringView base64_key)
{
    // NB: Some manifests break the key over several lines.
    StringBuilder cleaned;
    for (auto c : base64_key) {
        if (c != ' ' && c != '\n' && c != '\r' && c != '\t')
            cleaned.append(c);
    }
    auto key = decode_base64(cleaned.string_view());
    if (key.is_error() || key.value().size() < 32)
        return {};
    return chrome_extension_id_from_key(key.value());
}

namespace {

// A reader of the protocol buffers of the CRX3 header, which knows only the wire types it needs.
class ProtobufReader {
public:
    explicit ProtobufReader(ReadonlyBytes bytes)
        : m_bytes(bytes)
    {
    }

    bool at_end() const { return m_offset >= m_bytes.size(); }

    ErrorOr<u64> read_varint()
    {
        u64 value = 0;
        for (int shift = 0; shift < 64; shift += 7) {
            if (m_offset >= m_bytes.size())
                return Error::from_string_literal("Der Kopf der CRX-Datei ist unvollständig.");
            auto byte = m_bytes[m_offset++];
            value |= static_cast<u64>(byte & 0x7F) << shift;
            if (!(byte & 0x80))
                return value;
        }
        return Error::from_string_literal("Der Kopf der CRX-Datei ist ungültig.");
    }

    struct Field {
        u64 number { 0 };
        u8 wire_type { 0 };
        ReadonlyBytes bytes;
    };

    ErrorOr<Field> read_field()
    {
        auto tag = TRY(read_varint());
        Field field { .number = tag >> 3, .wire_type = static_cast<u8>(tag & 7), .bytes = {} };
        switch (field.wire_type) {
        case 0:
            TRY(read_varint());
            break;
        case 1:
            TRY(skip(8));
            break;
        case 2: {
            auto length = TRY(read_varint());
            if (length > m_bytes.size() - m_offset)
                return Error::from_string_literal("Der Kopf der CRX-Datei ist unvollständig.");
            field.bytes = m_bytes.slice(m_offset, length);
            m_offset += length;
            break;
        }
        case 5:
            TRY(skip(4));
            break;
        default:
            return Error::from_string_literal("Der Kopf der CRX-Datei ist ungültig.");
        }
        return field;
    }

private:
    ErrorOr<void> skip(size_t count)
    {
        if (count > m_bytes.size() - m_offset)
            return Error::from_string_literal("Der Kopf der CRX-Datei ist unvollständig.");
        m_offset += count;
        return {};
    }

    ReadonlyBytes m_bytes;
    size_t m_offset { 0 };
};

struct KeyProof {
    Crypto::PK::SPKIKeyType type;
    ReadonlyBytes public_key;
    ReadonlyBytes signature;
};

}

static u32 read_le32(ReadonlyBytes bytes, size_t offset)
{
    return bytes[offset] | (bytes[offset + 1] << 8) | (bytes[offset + 2] << 16) | (static_cast<u32>(bytes[offset + 3]) << 24);
}

ErrorOr<CrxVerification> verify_crx3(ReadonlyBytes file)
{
    CrxVerification result;
    if (file.size() < 12 || file.slice(0, 4) != "Cr24"sv.bytes() || read_le32(file, 4) != 3)
        return result;
    result.is_crx3 = true;
    auto header_size = static_cast<size_t>(read_le32(file, 8));
    if (header_size > file.size() - 12)
        return Error::from_string_literal("Die CRX-Datei ist unvollständig.");
    auto header = file.slice(12, header_size);
    auto archive = file.slice(12 + header_size);

    // https://chromium.googlesource.com/chromium/src/+/main/components/crx_file/crx3.proto: CrxFileHeader has the proofs
    // by RSA (2) and ECDSA (3) keys and the signed header data (10000), which is a SignedData with the crx_id (1).
    Vector<KeyProof> proofs;
    ReadonlyBytes signed_header_data;
    bool has_signed_header_data = false;
    ProtobufReader reader(header);
    while (!reader.at_end()) {
        auto field = TRY(reader.read_field());
        if (field.wire_type != 2)
            continue;
        if (field.number == 2 || field.number == 3) {
            KeyProof proof { .type = field.number == 2 ? Crypto::PK::SPKIKeyType::RSA : Crypto::PK::SPKIKeyType::ECP256, .public_key = {}, .signature = {} };
            ProtobufReader proof_reader(field.bytes);
            while (!proof_reader.at_end()) {
                auto proof_field = TRY(proof_reader.read_field());
                if (proof_field.wire_type != 2)
                    continue;
                if (proof_field.number == 1)
                    proof.public_key = proof_field.bytes;
                else if (proof_field.number == 2)
                    proof.signature = proof_field.bytes;
            }
            if (proofs.size() >= 16)
                return Error::from_string_literal("Die CRX-Datei hat zu viele Signaturen.");
            proofs.append(proof);
        } else if (field.number == 10000) {
            signed_header_data = field.bytes;
            has_signed_header_data = true;
        }
    }
    if (!has_signed_header_data || proofs.is_empty())
        return Error::from_string_literal("Die CRX-Datei ist nicht signiert.");

    Optional<ReadonlyBytes> crx_id;
    ProtobufReader signed_reader(signed_header_data);
    while (!signed_reader.at_end()) {
        auto field = TRY(signed_reader.read_field());
        if (field.number == 1 && field.wire_type == 2)
            crx_id = field.bytes;
    }
    if (!crx_id.has_value() || crx_id->size() != 16)
        return Error::from_string_literal("Die CRX-Datei nennt keine Erweiterungskennung.");

    // The signatures are over "CRX3 SignedData\0", the size of the signed header data as 4 bytes in little-endian
    // order, the signed header data and the archive.
    static constexpr auto prefix = "CRX3 SignedData\0"sv;
    auto message = TRY(ByteBuffer::create_uninitialized(prefix.length() + 4 + signed_header_data.size() + archive.size()));
    size_t offset = 0;
    message.overwrite(offset, prefix.characters_without_null_termination(), prefix.length());
    offset += prefix.length();
    u8 size_bytes[4] = {
        static_cast<u8>(signed_header_data.size()),
        static_cast<u8>(signed_header_data.size() >> 8),
        static_cast<u8>(signed_header_data.size() >> 16),
        static_cast<u8>(signed_header_data.size() >> 24),
    };
    message.overwrite(offset, size_bytes, 4);
    offset += 4;
    message.overwrite(offset, signed_header_data.data(), signed_header_data.size());
    offset += signed_header_data.size();
    message.overwrite(offset, archive.data(), archive.size());

    // https://chromium.googlesource.com/chromium/src/+/main/components/crx_file/crx_verifier.cc: the Chrome Web Store
    // signs every file it serves with its publisher key as well, whose SHA-256 hash is this.
    static constexpr u8 web_store_publisher_key_hash[32] = {
        0x61, 0xf7, 0xf2, 0xa6, 0xbf, 0xcf, 0x74, 0xcd, 0x0b, 0xc1, 0xfe, 0x24, 0x97, 0xcc, 0x9b, 0x04,
        0x25, 0x4c, 0x65, 0x8f, 0x79, 0xf2, 0x14, 0x53, 0x92, 0x86, 0x7e, 0xa8, 0x36, 0x63, 0x67, 0xcf
    };

    // NB: Many extensions in the store were made years ago with 1024-bit RSA keys, which Chrome still takes. Such a key
    //     alone could be forged with enough effort, so it only counts when the store's own ECDSA key signed the file too.
    static constexpr int legacy_rsa_bits = 1024;
    auto expected_id = chrome_extension_id_from_hash_prefix(*crx_id);
    bool proven = false;
    bool has_legacy_key = false;
    for (auto const& proof : proofs) {
        if (!TRY(Crypto::PK::spki_verify_sha256(proof.type, proof.public_key, message, proof.signature))) {
            if (proof.type != Crypto::PK::SPKIKeyType::RSA || !TRY(Crypto::PK::spki_verify_sha256(proof.type, proof.public_key, message, proof.signature, legacy_rsa_bits)))
                return Error::from_string_literal("Eine Signatur der CRX-Datei ist ungültig. Die Datei wurde verändert oder ist beschädigt.");
            has_legacy_key = true;
        }
        if (chrome_extension_id_from_key(proof.public_key) == expected_id)
            proven = true;
        auto key_hash = Crypto::Hash::digest(Crypto::Hash::HashKind::SHA256, proof.public_key);
        if (key_hash.bytes() == ReadonlyBytes { web_store_publisher_key_hash, sizeof(web_store_publisher_key_hash) })
            result.from_web_store = true;
    }
    if (!proven)
        return Error::from_string_literal("Keine Signatur der CRX-Datei stammt vom Schlüssel der Erweiterung.");
    if (has_legacy_key && !result.from_web_store)
        return Error::from_string_literal("Die CRX-Datei ist mit einem zu schwachen Schlüssel signiert (unter 2048 Bit) und nicht vom Chrome Web Store bestätigt.");
    result.id = expected_id;
    return result;
}

}
