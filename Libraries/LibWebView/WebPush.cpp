/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Endian.h>
#include <AK/Memory.h>
#include <AK/Random.h>
#include <AK/ScopeGuard.h>
#include <LibCrypto/Authentication/HMAC.h>
#include <LibCrypto/PK/P256.h>
#include <LibWebView/WebPush.h>

namespace WebView {

// NB: Push services carry messages of 4 KiB at most; a larger body is no Web Push message.
static constexpr size_t maximum_message_size = 8 * KiB;

ErrorOr<WebPushKeys> WebPushKeys::generate()
{
    auto pair = TRY(Crypto::PK::p256_generate_key_pair());
    auto auth_secret = TRY(ByteBuffer::create_zeroed(16));
    fill_with_random(auth_secret.bytes());
    return WebPushKeys { move(pair.private_key), move(pair.public_key), move(auth_secret) };
}

static ErrorOr<ByteBuffer> hmac_sha256(ReadonlyBytes key, ReadonlyBytes message)
{
    auto digest = TRY(Crypto::Authentication::hmac(Crypto::Hash::HashKind::SHA256, key, message));
    auto result = TRY(ByteBuffer::copy(digest.bytes()));
    secure_zero(digest.data.data(), digest.data.size());
    return result;
}

// HKDF-Expand for one block, which is all the keys here need.
static ErrorOr<ByteBuffer> hkdf_expand(ReadonlyBytes prk, ReadonlyBytes info, size_t length)
{
    auto input = TRY(ByteBuffer::copy(info));
    TRY(input.try_append(static_cast<u8>(1)));
    auto block = TRY(hmac_sha256(prk, input));
    block.resize(length);
    return block;
}

ErrorOr<ByteBuffer> decrypt_web_push_message(ReadonlyBytes body, WebPushKeys const& keys)
{
    // https://www.rfc-editor.org/rfc/rfc8188#section-2.1
    // salt (16) | rs (4) | idlen (1) | keyid (idlen) | records
    if (body.size() > maximum_message_size || body.size() < 21)
        return Error::from_string_literal("Not a Web Push message");
    auto salt = body.slice(0, 16);
    u32 record_size = (body[16] << 24) | (body[17] << 16) | (body[18] << 8) | body[19];
    auto key_id_length = body[20];
    // https://www.rfc-editor.org/rfc/rfc8291#section-4: the key id is the sender's public key.
    if (key_id_length != 65 || body.size() < 21u + key_id_length || record_size < 18)
        return Error::from_string_literal("Not a Web Push message");
    auto sender_public_key = body.slice(21, key_id_length);
    auto records = body.slice(21 + key_id_length);

    // https://www.rfc-editor.org/rfc/rfc8291#section-3.4
    auto ecdh_secret = TRY(Crypto::PK::p256_ecdh(keys.private_key, sender_public_key));
    ScopeGuard forget_secret = [&] { secure_zero(ecdh_secret.data(), ecdh_secret.size()); };
    auto prk_key = TRY(hmac_sha256(keys.auth_secret, ecdh_secret));
    ByteBuffer key_info;
    TRY(key_info.try_append("WebPush: info"sv.bytes()));
    TRY(key_info.try_append(static_cast<u8>(0)));
    TRY(key_info.try_append(keys.public_key.bytes()));
    TRY(key_info.try_append(sender_public_key));
    auto ikm = TRY(hkdf_expand(prk_key, key_info, 32));
    secure_zero(prk_key.data(), prk_key.size());

    // https://www.rfc-editor.org/rfc/rfc8188#section-2.2
    auto prk = TRY(hmac_sha256(salt, ikm));
    secure_zero(ikm.data(), ikm.size());
    ByteBuffer cek_info;
    TRY(cek_info.try_append("Content-Encoding: aes128gcm"sv.bytes()));
    TRY(cek_info.try_append(static_cast<u8>(0)));
    ByteBuffer nonce_info;
    TRY(nonce_info.try_append("Content-Encoding: nonce"sv.bytes()));
    TRY(nonce_info.try_append(static_cast<u8>(0)));
    auto cek = TRY(hkdf_expand(prk, cek_info, 16));
    auto base_nonce = TRY(hkdf_expand(prk, nonce_info, 12));
    secure_zero(prk.data(), prk.size());
    ScopeGuard forget_cek = [&] { secure_zero(cek.data(), cek.size()); };

    ByteBuffer plaintext;
    u64 sequence = 0;
    while (!records.is_empty()) {
        auto record = records.slice(0, min<size_t>(record_size, records.size()));
        records = records.slice(record.size());
        auto nonce = TRY(ByteBuffer::copy(base_nonce));
        for (size_t i = 0; i < 8; ++i)
            nonce[11 - i] ^= static_cast<u8>(sequence >> (8 * i));
        ++sequence;
        auto decrypted = TRY(Crypto::Cipher::aes_128_gcm_decrypt(cek, nonce, record));
        // https://www.rfc-editor.org/rfc/rfc8188#section-2: the padding ends in a delimiter, 2 for the last record.
        size_t end = decrypted.size();
        while (end > 0 && decrypted[end - 1] == 0)
            --end;
        if (end == 0)
            return Error::from_string_literal("A record of the Web Push message has no delimiter");
        auto delimiter = decrypted[end - 1];
        auto is_last = records.is_empty();
        if ((is_last && delimiter != 2) || (!is_last && delimiter != 1))
            return Error::from_string_literal("A record of the Web Push message has the wrong delimiter");
        TRY(plaintext.try_append(decrypted.bytes().slice(0, end - 1)));
    }
    return plaintext;
}

}
