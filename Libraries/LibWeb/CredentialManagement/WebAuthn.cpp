/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Base64.h>
#include <AK/JsonObject.h>
#include <LibCrypto/Hash/Hash.h>
#include <LibGC/Heap.h>
#include <LibJS/HostClassBuilder.h>
#include <LibJS/Runtime/VM.h>
#include <LibURL/PublicSuffixData.h>
#include <LibWeb/DOM/Document.h>
#include <LibWeb/HTML/LocalNavigable.h>
#include <LibWeb/HTML/Window.h>
#include <LibWeb/Page/Page.h>

namespace Web::CredentialManagement {

namespace {

// The options of a WebAuthn ceremony, as the Rust bindings pass them. See public_key_credential.rs.
struct WebAuthnOptionsAbi {
    bool is_create;
    ReadonlyBytes rp_id;
    bool has_rp_id;
    ReadonlyBytes rp_name;
    ReadonlyBytes user_id;
    ReadonlyBytes user_name;
    ReadonlyBytes user_display_name;
    ReadonlyBytes challenge;
    bool supports_es256;
    bool wants_cross_platform;
    u32 timeout_ms;
    ReadonlyBytes credential_ids;
};

struct WebAuthnResultAbi {
    ReadonlyBytes error;
    ReadonlyBytes credential_id;
    ReadonlyBytes client_data_json;
    ReadonlyBytes authenticator_data;
    ReadonlyBytes attestation_object;
    ReadonlyBytes public_key;
    ReadonlyBytes signature;
    ReadonlyBytes user_handle;
    bool has_user_handle;
};

}

extern "C" {
void web_rust_webauthn_complete(JSVM*, GC::Cell* request, WebAuthnResultAbi const&);
void web_webauthn_run_ceremony(HTML::Window*, GC::Cell* request, WebAuthnOptionsAbi const&);
}

static void complete(GC::Cell& request, StringView error, Page::WebAuthnCeremonyResult const& result = {}, ReadonlyBytes client_data_json = {})
{
    WebAuthnResultAbi abi {
        .error = error.bytes(),
        .credential_id = result.credential_id,
        .client_data_json = client_data_json,
        .authenticator_data = result.authenticator_data,
        .attestation_object = result.attestation_object,
        .public_key = result.public_key,
        .signature = result.signature,
        .user_handle = result.user_handle.has_value() ? result.user_handle->bytes() : ReadonlyBytes {},
        .has_user_handle = result.user_handle.has_value(),
    };
    web_rust_webauthn_complete(JS::HostABI::vm_to_abi(JS::VM::the()), &request, abi);
}

// https://html.spec.whatwg.org/multipage/browsers.html#is-a-registrable-domain-suffix-of-or-is-equal-to
static bool is_registrable_domain_suffix_of_or_is_equal_to(StringView host_suffix, URL::Host const& original_host)
{
    auto host = original_host.serialize();
    if (host_suffix == host.bytes_as_string_view())
        return true;

    // An address has no other domain than itself.
    if (!original_host.is_domain() || host_suffix.is_empty())
        return false;
    if (!host.bytes_as_string_view().ends_with(host_suffix) || host.bytes()[host.bytes().size() - host_suffix.length() - 1] != '.')
        return false;

    // A public suffix, such as com or co.uk, is no site's own.
    return !URL::PublicSuffixData::is_matching_public_suffix(host_suffix, URL::PublicSuffixData::IncludeStarRule::Yes);
}

static Vector<ByteBuffer> unpack_credential_ids(ReadonlyBytes packed)
{
    Vector<ByteBuffer> ids;
    while (packed.size() >= 2) {
        size_t length = (packed[0] << 8) | packed[1];
        if (packed.size() < 2 + length)
            break;
        ids.append(MUST(ByteBuffer::copy(packed.slice(2, length))));
        packed = packed.slice(2 + length);
    }
    return ids;
}

// https://w3c.github.io/webauthn/#sctn-createCredential
// https://w3c.github.io/webauthn/#sctn-getAssertion
void web_webauthn_run_ceremony(HTML::Window* window, GC::Cell* request, WebAuthnOptionsAbi const& options)
{
    auto& document = window->associated_document();
    auto const& origin = document.origin();

    // NB: Only a document of a secure origin gets here, as the interface is [SecureContext]. A frame of another site
    //     than its top-level document is not allowed passkeys, as no permissions policy lets it.
    if (origin.is_opaque() || !document.navigable() || !document.navigable()->active_document_top_level_origin().has_value() || !document.navigable()->active_document_top_level_origin()->is_same_origin(origin)) {
        complete(*request, "NotAllowedError"sv);
        return;
    }

    // The relying party is the site the passkey is for: by default the origin's own host, or a registrable domain of it.
    auto const& host = origin.host();
    auto rp_id = options.has_rp_id ? MUST(String::from_utf8(StringView { options.rp_id })) : host.serialize();
    if (!is_registrable_domain_suffix_of_or_is_equal_to(rp_id, host)) {
        complete(*request, "SecurityError"sv);
        return;
    }

    if (options.is_create && !options.supports_es256) {
        complete(*request, "NotSupportedError"sv);
        return;
    }
    // NB: The browser's own authenticator is a platform one, so a request for a security key cannot be met.
    if (options.is_create && options.wants_cross_platform) {
        complete(*request, "NotAllowedError"sv);
        return;
    }

    // https://w3c.github.io/webauthn/#dictionary-client-data
    JsonObject client_data;
    client_data.set("type"sv, options.is_create ? "webauthn.create"sv : "webauthn.get"sv);
    client_data.set("challenge"sv, MUST(encode_base64url(options.challenge, AK::OmitPadding::Yes)));
    client_data.set("origin"sv, origin.serialize());
    client_data.set("crossOrigin"sv, false);
    auto client_data_json = client_data.serialized();
    auto client_data_hash = ::Crypto::Hash::digest(::Crypto::Hash::HashKind::SHA256, client_data_json.bytes());

    Page::WebAuthnCeremony ceremony {
        .is_create = options.is_create,
        .origin = origin.serialize(),
        .rp_id = move(rp_id),
        .rp_name = MUST(String::from_utf8(StringView { options.rp_name })),
        .user_id = MUST(ByteBuffer::copy(options.user_id)),
        .user_name = MUST(String::from_utf8(StringView { options.user_name })),
        .user_display_name = MUST(String::from_utf8(StringView { options.user_display_name })),
        .client_data_hash = MUST(ByteBuffer::copy(client_data_hash.bytes())),
        .credential_ids = unpack_credential_ids(options.credential_ids),
    };

    auto client_data_bytes = MUST(ByteBuffer::copy(client_data_json.bytes()));
    document.page().request_webauthn_ceremony(move(ceremony), GC::create_function(GC::Heap::the(), GC::captures(GC::Ref { *request }, move(client_data_bytes)), [](auto& request, auto& client_data_bytes, Page::WebAuthnCeremonyResult const& result) {
        complete(*request, result.error, result, client_data_bytes);
    }));
}

}
