/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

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
    u8 user_verification;
    ReadonlyBytes appid;
    bool has_appid;
    bool conditional;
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
    bool cross_platform;
    bool appid_used;
};

}

extern "C" {
void web_rust_webauthn_complete(JSVM*, GC::Cell* request, WebAuthnResultAbi const&);
u64 web_webauthn_run_ceremony(HTML::Window*, GC::Cell* request, WebAuthnOptionsAbi const&);
void web_webauthn_abort_ceremony(HTML::Window*, u64 ceremony_id);
}

static void complete(GC::Cell& request, StringView error, Page::WebAuthnCeremonyResult const& result = {})
{
    WebAuthnResultAbi abi {
        .error = error.bytes(),
        .credential_id = result.credential_id,
        .client_data_json = result.client_data_json,
        .authenticator_data = result.authenticator_data,
        .attestation_object = result.attestation_object,
        .public_key = result.public_key,
        .signature = result.signature,
        .user_handle = result.user_handle.has_value() ? result.user_handle->bytes() : ReadonlyBytes {},
        .has_user_handle = result.user_handle.has_value(),
        .cross_platform = (result.flags & Page::WebAuthnCeremonyFlags::CrossPlatform) != 0,
        .appid_used = (result.flags & Page::WebAuthnCeremonyFlags::AppIdUsed) != 0,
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
u64 web_webauthn_run_ceremony(HTML::Window* window, GC::Cell* request, WebAuthnOptionsAbi const& options)
{
    auto& document = window->associated_document();
    auto const& origin = document.origin();

    // NB: Only a document of a secure origin gets here, as the interface is [SecureContext]. A frame of another site
    //     than its top-level document is not allowed passkeys, as no permissions policy lets it.
    if (origin.is_opaque() || !document.navigable() || !document.navigable()->active_document_top_level_origin().has_value() || !document.navigable()->active_document_top_level_origin()->is_same_origin(origin)) {
        complete(*request, "NotAllowedError"sv);
        return 0;
    }

    // The relying party is the site the passkey is for: by default the origin's own host, or a registrable domain of it.
    auto const& host = origin.host();
    auto rp_id = options.has_rp_id ? MUST(String::from_utf8(StringView { options.rp_id })) : host.serialize();
    if (!is_registrable_domain_suffix_of_or_is_equal_to(rp_id, host)) {
        complete(*request, "SecurityError"sv);
        return 0;
    }

    if (options.is_create && !options.supports_es256) {
        complete(*request, "NotSupportedError"sv);
        return 0;
    }

    // NB: The browser process checks the relying party again against the document it knows the page shows, and writes
    //     the client data with the origin of that document, so a page cannot sign in for a site it does not show.
    Page::WebAuthnCeremony ceremony {
        .is_create = options.is_create,
        .rp_id = move(rp_id),
        .rp_name = MUST(String::from_utf8(StringView { options.rp_name })),
        .user_id = MUST(ByteBuffer::copy(options.user_id)),
        .user_name = MUST(String::from_utf8(StringView { options.user_name })),
        .user_display_name = MUST(String::from_utf8(StringView { options.user_display_name })),
        .challenge = MUST(ByteBuffer::copy(options.challenge)),
        .user_verification = min<u8>(options.user_verification, 2),
        .credential_ids = unpack_credential_ids(options.credential_ids),
        .appid = options.has_appid ? MUST(String::from_utf8(StringView { options.appid })) : Optional<String> {},
        .wants_security_key = options.is_create && options.wants_cross_platform,
        .conditional = !options.is_create && options.conditional,
    };

    return document.page().request_webauthn_ceremony(move(ceremony), GC::create_function(GC::Heap::the(), GC::captures(GC::Ref { *request }), [](auto& request, Page::WebAuthnCeremonyResult const& result) {
        complete(*request, result.error, result);
    }));
}

// https://w3c.github.io/webauthn/#sctn-createCredential step 22 and #sctn-getAssertion step 20
void web_webauthn_abort_ceremony(HTML::Window* window, u64 ceremony_id)
{
    window->associated_document().page().abort_webauthn_ceremony(ceremony_id);
}

}
