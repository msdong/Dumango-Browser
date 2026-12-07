/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! PublicKeyCredential, https://w3c.github.io/webauthn/#iface-pkcredential

use core::cell::Cell;
use core::ffi::c_void;
use core::ptr::NonNull;
use std::sync::LazyLock;

use ak::Utf16String;
use libjs_rust::api::{
    Array, ArrayBuffer, ArrayBufferShared, EmbedderCell, EmbedderClass, EmbedderValue, ErrorKind, ErrorType, Gc, GcRefCell,
    NativeFunction, Object, PrimitiveString, Throw, PropertyKey, PropertyKind, Realm, ThrowCompletionOr, Trace, Value, Vm,
};

use super::authenticator_assertion_response::AuthenticatorAssertionResponse;
use super::authenticator_attestation_response::AuthenticatorAttestationResponse;
use super::authenticator_response::{AnyAuthenticatorResponse, AuthenticatorResponse};
use super::credential::Credential;
use crate::bindings::conversions::{
    BufferSource, BufferSourceRules, UsvString, dictionary_member, dictionary_object, sequence_from_js, to_buffer_source,
    to_dom_string,
};
use crate::bindings::global_object::window_from_global_object;
use crate::bindings::interface::{Inherits, Ref, Wrappable, allocate, with_temporary_execution_context, wrap};
use crate::bindings::promise::{
    WebIdlPromise, create_rejected_promise_from_exception, create_resolved_promise, reject_promise_with_exception,
    resolve_promise,
};
use crate::bindings::environment_settings_object::relevant_settings_object;
use crate::dom::document::is_a_registrable_domain_suffix_of_or_is_equal_to;
use liburl_rust::origin::Origin;
use crate::bindings::{CallContext, Exception, WebIdlResult};
use crate::dom::abort_signal::{AbortAlgorithm, AbortSignal};

/// https://w3c.github.io/webauthn/#dictdef-publickeycredentialentity
pub(crate) struct PublicKeyCredentialEntity {
    pub(crate) name: Utf16String,
}

/// https://w3c.github.io/webauthn/#dictdef-publickeycredentialrpentity
pub(crate) struct PublicKeyCredentialRpEntity {
    pub(crate) parent: PublicKeyCredentialEntity,
    pub(crate) id: Option<Utf16String>,
}

/// https://w3c.github.io/webauthn/#dictdef-publickeycredentialuserentity
pub(crate) struct PublicKeyCredentialUserEntity {
    pub(crate) parent: PublicKeyCredentialEntity,
    pub(crate) id: BufferSource,
    pub(crate) display_name: Utf16String,
}

/// https://w3c.github.io/webauthn/#dictdef-publickeycredentialparameters
pub(crate) struct PublicKeyCredentialParameters {
    pub(crate) r#type: Utf16String,
    pub(crate) alg: i32,
}

/// https://w3c.github.io/webauthn/#dictdef-authenticatorselectioncriteria
pub(crate) struct AuthenticatorSelectionCriteria {
    pub(crate) authenticator_attachment: Option<Utf16String>,
    #[expect(dead_code, reason = "every passkey of the browser's own authenticator is discoverable")]
    pub(crate) resident_key: Option<Utf16String>,
    #[expect(dead_code, reason = "every passkey of the browser's own authenticator is discoverable")]
    pub(crate) require_resident_key: bool,
    pub(crate) user_verification: Utf16String,
}

/// https://w3c.github.io/webauthn/#dictdef-publickeycredentialcreationoptions
pub(crate) struct PublicKeyCredentialCreationOptions {
    pub(crate) rp: PublicKeyCredentialRpEntity,
    pub(crate) user: PublicKeyCredentialUserEntity,
    pub(crate) challenge: BufferSource,
    pub(crate) pub_key_cred_params: Vec<PublicKeyCredentialParameters>,
    pub(crate) timeout: Option<u32>,
    pub(crate) exclude_credentials: Option<Value>,
    pub(crate) authenticator_selection: Option<AuthenticatorSelectionCriteria>,
    #[expect(dead_code, reason = "the browser's own authenticator gives no attestation")]
    pub(crate) attestation: Utf16String,
}

/// https://w3c.github.io/webauthn/#dictdef-publickeycredentialrequestoptions
pub(crate) struct PublicKeyCredentialRequestOptions {
    pub(crate) challenge: BufferSource,
    pub(crate) timeout: Option<u32>,
    pub(crate) rp_id: Option<Utf16String>,
    pub(crate) allow_credentials: Option<Value>,
    pub(crate) user_verification: Utf16String,
    pub(crate) extensions: Option<Value>,
}

#[derive(Trace)]
#[gc(crate = libjs_rust)]
pub(crate) struct PublicKeyCredential {
    credential: Credential,
    raw_id: Gc<ArrayBuffer>,
    response: AnyAuthenticatorResponse,
    cross_platform: bool,
    // https://w3c.github.io/webauthn/#sctn-appid-extension: whether the AppID was used, if the page asked for it.
    appid_used: Option<bool>,
}

impl Wrappable for PublicKeyCredential {}

impl Inherits<Credential> for PublicKeyCredential {
    fn parent(&self) -> &Credential {
        &self.credential
    }
}

impl PublicKeyCredential {
    // https://w3c.github.io/webauthn/#dom-publickeycredential-rawid
    pub(crate) fn raw_id(&self, _: &mut CallContext) -> WebIdlResult<Gc<ArrayBuffer>> {
        Ok(self.raw_id)
    }

    // https://w3c.github.io/webauthn/#dom-publickeycredential-response
    pub(crate) fn response(&self, _: &mut CallContext) -> WebIdlResult<AnyAuthenticatorResponse> {
        Ok(self.response)
    }

    // https://w3c.github.io/webauthn/#dom-publickeycredential-authenticatorattachment
    pub(crate) fn authenticator_attachment(&self, _: &mut CallContext) -> WebIdlResult<Option<Utf16String>> {
        Ok(Some(Utf16String::from_utf8(if self.cross_platform { "cross-platform" } else { "platform" })))
    }

    // https://w3c.github.io/webauthn/#dom-publickeycredential-getclientextensionresults
    pub(crate) fn get_client_extension_results(&self, cx: &mut CallContext) -> WebIdlResult<Gc<Object>> {
        static APPID_KEY: LazyLock<PropertyKey> = LazyLock::new(|| PropertyKey::from_utf8("appid"));
        let realm = cx.realm();
        let results = Object::create(cx.vm(), realm, Some(realm.intrinsics().object_prototype(cx.vm())));
        if let Some(appid_used) = self.appid_used {
            results.create_data_property(cx.vm(), &APPID_KEY, Value::from_bool(appid_used), None, None)?;
        }
        Ok(results)
    }

    // https://w3c.github.io/webauthn/#dom-publickeycredential-isconditionalmediationavailable
    pub(crate) fn is_conditional_mediation_available(cx: &mut CallContext) -> WebIdlResult<WebIdlPromise> {
        // NB: The browser offers a site's passkeys in the autofill of a field whose autocomplete has the webauthn token.
        Ok(create_resolved_promise(cx.vm(), cx.realm(), Value::from_bool(true)))
    }

    // https://w3c.github.io/webauthn/#sctn-getClientCapabilities
    // What the browser's WebAuthn can do: passkeys kept by the browser itself and unlocked by the user, and the FIDO AppID
    // extension, and passkeys offered in a form field's autofill; not yet phones as authenticators or the signal methods.
    // NB: The keys are in lexicographic order, as the specification requires.
    pub(crate) fn get_client_capabilities(cx: &mut CallContext) -> WebIdlResult<WebIdlPromise> {
        let realm = cx.realm();
        let capabilities = Object::create(cx.vm(), realm, Some(realm.intrinsics().object_prototype(cx.vm())));
        for (name, value) in [
            ("conditionalCreate", false),
            ("conditionalGet", true),
            ("extension:appid", true),
            ("hybridTransport", false),
            ("passkeyPlatformAuthenticator", true),
            ("relatedOrigins", false),
            ("signalAllAcceptedCredentials", false),
            ("signalCurrentUserDetails", false),
            ("signalUnknownCredential", false),
            ("userVerifyingPlatformAuthenticator", true),
        ] {
            capabilities.create_data_property(cx.vm(), &PropertyKey::from_utf8(name), Value::from_bool(value), None, None)?;
        }
        Ok(create_resolved_promise(cx.vm(), cx.realm(), Value::from_object(capabilities)))
    }

    // https://w3c.github.io/webauthn/#sctn-parseCreationOptionsFromJSON
    pub(crate) fn parse_creation_options_from_json(cx: &mut CallContext, options: Value) -> WebIdlResult<Value> {
        parse_options_from_json(cx, options, "PublicKeyCredentialCreationOptionsJSON", &[
            ("rp", JsonMember::Copy),
            ("user", JsonMember::User),
            ("challenge", JsonMember::Bytes),
            ("pubKeyCredParams", JsonMember::Copy),
            ("timeout", JsonMember::Copy),
            ("excludeCredentials", JsonMember::Descriptors),
            ("authenticatorSelection", JsonMember::Copy),
            ("hints", JsonMember::SequenceWithDefault),
            ("attestation", JsonMember::StringWithDefault("none")),
            ("attestationFormats", JsonMember::SequenceWithDefault),
            ("extensions", JsonMember::Extensions),
        ])
    }

    // https://w3c.github.io/webauthn/#sctn-parseRequestOptionsFromJSON
    pub(crate) fn parse_request_options_from_json(cx: &mut CallContext, options: Value) -> WebIdlResult<Value> {
        parse_options_from_json(cx, options, "PublicKeyCredentialRequestOptionsJSON", &[
            ("challenge", JsonMember::Bytes),
            ("timeout", JsonMember::Copy),
            ("rpId", JsonMember::Copy),
            ("allowCredentials", JsonMember::Descriptors),
            ("userVerification", JsonMember::StringWithDefault("preferred")),
            ("hints", JsonMember::SequenceWithDefault),
            ("extensions", JsonMember::Extensions),
        ])
    }

    // https://w3c.github.io/webauthn/#dom-publickeycredential-signalunknowncredential
    pub(crate) fn signal_unknown_credential(cx: &mut CallContext, options: Value) -> WebIdlResult<WebIdlPromise> {
        Ok(signal_credential_change(cx, options, "UnknownCredentialOptions", &[("credentialId", SignalMember::Base64Url)]))
    }

    // https://w3c.github.io/webauthn/#dom-publickeycredential-signalallacceptedcredentials
    pub(crate) fn signal_all_accepted_credentials(cx: &mut CallContext, options: Value) -> WebIdlResult<WebIdlPromise> {
        Ok(signal_credential_change(cx, options, "AllAcceptedCredentialsOptions", &[
            ("userId", SignalMember::Base64Url),
            ("allAcceptedCredentialIds", SignalMember::Base64UrlSequence),
        ]))
    }

    // https://w3c.github.io/webauthn/#dom-publickeycredential-signalcurrentuserdetails
    pub(crate) fn signal_current_user_details(cx: &mut CallContext, options: Value) -> WebIdlResult<WebIdlPromise> {
        Ok(signal_credential_change(cx, options, "CurrentUserDetailsOptions", &[
            ("userId", SignalMember::Base64Url),
            ("name", SignalMember::String),
            ("displayName", SignalMember::String),
        ]))
    }

    // https://w3c.github.io/webauthn/#dom-publickeycredential-tojson
    pub(crate) fn to_json(&self, cx: &mut CallContext) -> WebIdlResult<Gc<Object>> {
        let vm = cx.vm();
        let realm = cx.realm();
        let new_object = || Object::create(vm, realm, Some(realm.intrinsics().object_prototype(vm)));
        let set = |object: Gc<Object>, name: &str, value: Value| {
            object.create_data_property(vm, &PropertyKey::from_utf8(name), value, None, None).map(|_| ())
        };
        let encoded = |buffer: Gc<ArrayBuffer>| -> ThrowCompletionOr<Value> {
            let bytes = bytes_of_buffer(vm, buffer)?;
            Ok(Value::from_string(PrimitiveString::create(vm, Utf16String::from_utf8(&base64url(&bytes)))))
        };

        let response = new_object();
        match self.response {
            AnyAuthenticatorResponse::AuthenticatorAssertionResponse(assertion) => {
                set(response, "clientDataJSON", encoded(assertion.parent().client_data_json(cx)?)?)?;
                set(response, "authenticatorData", encoded(assertion.authenticator_data(cx)?)?)?;
                set(response, "signature", encoded(assertion.signature(cx)?)?)?;
                if let Some(user_handle) = assertion.user_handle(cx)? {
                    set(response, "userHandle", encoded(user_handle)?)?;
                }
            },
            AnyAuthenticatorResponse::AuthenticatorAttestationResponse(attestation) => {
                set(response, "clientDataJSON", encoded(attestation.parent().client_data_json(cx)?)?)?;
                set(response, "authenticatorData", encoded(attestation.get_authenticator_data(cx)?)?)?;
                let transports: Vec<Value> = attestation.get_transports(cx)?.iter().map(|transport| Value::from_string(PrimitiveString::create(vm, transport.clone()))).collect();
                set(response, "transports", Value::from_object(Array::create_from(vm, realm, &transports).upcast::<Object>()))?;
                if let Some(public_key) = attestation.get_public_key(cx)? {
                    set(response, "publicKey", encoded(public_key)?)?;
                }
                set(response, "publicKeyAlgorithm", Value::from_f64(attestation.get_public_key_algorithm(cx)? as f64))?;
                set(response, "attestationObject", encoded(attestation.attestation_object(cx)?)?)?;
            },
            AnyAuthenticatorResponse::AuthenticatorResponse(base) => {
                set(response, "clientDataJSON", encoded(base.client_data_json(cx)?)?)?;
            },
        }

        let json = new_object();
        set(json, "id", encoded(self.raw_id)?)?;
        set(json, "rawId", encoded(self.raw_id)?)?;
        set(json, "response", Value::from_object(response))?;
        if let Some(attachment) = self.authenticator_attachment(cx)? {
            set(json, "authenticatorAttachment", Value::from_string(PrimitiveString::create(vm, attachment)))?;
        }
        set(json, "clientExtensionResults", Value::from_object(self.get_client_extension_results(cx)?))?;
        set(json, "type", Value::from_string(PrimitiveString::create(vm, Utf16String::from_utf8("public-key"))))?;
        Ok(json)
    }

    // https://w3c.github.io/webauthn/#dom-publickeycredential-isuserverifyingplatformauthenticatoravailable
    pub(crate) fn is_user_verifying_platform_authenticator_available(cx: &mut CallContext) -> WebIdlResult<WebIdlPromise> {
        Ok(create_resolved_promise(cx.vm(), cx.realm(), Value::from_bool(true)))
    }
}

/// The options of a WebAuthn ceremony, as LibWeb takes them. Each list of credential IDs is packed into one buffer, each
/// ID after its length as two big-endian bytes.
#[repr(C)]
struct WebAuthnOptionsAbi<'a> {
    is_create: bool,
    rp_id: ak::Span<'a, u8>,
    has_rp_id: bool,
    rp_name: ak::Span<'a, u8>,
    user_id: ak::Span<'a, u8>,
    user_name: ak::Span<'a, u8>,
    user_display_name: ak::Span<'a, u8>,
    challenge: ak::Span<'a, u8>,
    supports_es256: bool,
    wants_cross_platform: bool,
    timeout_ms: u32,
    credential_ids: ak::Span<'a, u8>,
    user_verification: u8,
    appid: ak::Span<'a, u8>,
    has_appid: bool,
    // https://w3c.github.io/webauthn/#sctn-conditional-mediation: the passkeys are offered in the autofill of a form
    // field instead of in a prompt of their own.
    conditional: bool,
}

/// The outcome of a WebAuthn ceremony. An error names the DOMException to reject with.
#[repr(C)]
pub(crate) struct WebAuthnResultAbi<'a> {
    error: ak::Span<'a, u8>,
    credential_id: ak::Span<'a, u8>,
    client_data_json: ak::Span<'a, u8>,
    authenticator_data: ak::Span<'a, u8>,
    attestation_object: ak::Span<'a, u8>,
    public_key: ak::Span<'a, u8>,
    signature: ak::Span<'a, u8>,
    user_handle: ak::Span<'a, u8>,
    has_user_handle: bool,
    cross_platform: bool,
    appid_used: bool,
}

unsafe extern "C" {
    /// Starts the ceremony and returns its ID, or 0 if it ended at once.
    fn web_webauthn_run_ceremony(window: *mut c_void, request: *mut c_void, options: &WebAuthnOptionsAbi<'_>) -> u64;
    /// Ends a ceremony that the page aborted: its prompt closes and its answer is dropped.
    fn web_webauthn_abort_ceremony(window: *mut c_void, ceremony_id: u64);
}

#[derive(Trace)]
#[gc(crate = libjs_rust)]
struct WebAuthnRequest {
    promise: WebIdlPromise,
    realm: Gc<Realm>,
    #[gc(untraced)]
    asked_for_appid: bool,
    /// https://w3c.github.io/webappsec-credential-management/#dom-credentialrequestoptions-signal
    signal: GcRefCell<Option<Ref<AbortSignal>>>,
    #[gc(untraced)]
    signal_algorithm_id: Cell<Option<u64>>,
    /// The ID of the ceremony that runs, or 0 once it ended.
    #[gc(untraced)]
    ceremony_id: Cell<u64>,
}

impl WebAuthnRequest {
    /// Stops following the signal, once the request ended.
    fn forget_signal(&self, vm: &Vm) {
        let signal = self.signal.borrow_mut(vm).take();
        if let (Some(signal), Some(id)) = (signal, self.signal_algorithm_id.take()) {
            signal.remove_abort_algorithm(vm, id);
        }
    }
}

static WEBAUTHN_REQUEST_CLASS: EmbedderClass<WebAuthnRequest> = EmbedderClass::new("WebAuthnRequest");

impl EmbedderValue for WebAuthnRequest {
    const CLASS: &'static EmbedderClass<Self> = &WEBAUTHN_REQUEST_CLASS;
}

fn utf8(string: &Utf16String) -> String {
    String::from_utf16_lossy(&string.to_utf16())
}

fn copy_of_bytes(buffer_source: &BufferSource) -> Vec<u8> {
    // SAFETY: Copying the bytes neither runs script nor allocates a cell.
    unsafe { buffer_source.with_bytes(|bytes| bytes.to_vec()) }
}

// https://w3c.github.io/webauthn/#dictdef-publickeycredentialdescriptor
// The IDs of the descriptors of public keys in a sequence<PublicKeyCredentialDescriptor>, packed for LibWeb.
fn pack_credential_ids(vm: &Vm, descriptors: Option<Value>) -> ThrowCompletionOr<Vec<u8>> {
    static TYPE_KEY: LazyLock<PropertyKey> = LazyLock::new(|| PropertyKey::from_utf8("type"));
    static ID_KEY: LazyLock<PropertyKey> = LazyLock::new(|| PropertyKey::from_utf8("id"));

    let mut packed = Vec::new();
    let Some(descriptors) = descriptors.filter(|descriptors| !descriptors.is_undefined()) else {
        return Ok(packed);
    };

    let rules = BufferSourceRules {
        allow_shared: false,
        allow_resizable: false,
    };
    let ids = sequence_from_js(vm, descriptors, Vec::new(), |descriptor| {
        let object = dictionary_object(vm, descriptor, "PublicKeyCredentialDescriptor")?;
        let r#type = match dictionary_member(vm, object, &TYPE_KEY)? {
            Some(member) => to_dom_string(vm, member)?,
            None => return vm.throw_completion(ErrorKind::TypeError, ErrorType::MissingRequiredProperty, &[&"type"]),
        };
        let id = match dictionary_member(vm, object, &ID_KEY)? {
            Some(member) => to_buffer_source(vm, member, &rules)?,
            None => return vm.throw_completion(ErrorKind::TypeError, ErrorType::MissingRequiredProperty, &[&"id"]),
        };
        Ok((utf8(&r#type) == "public-key").then(|| copy_of_bytes(&id)))
    })?;

    for id in ids.into_iter().flatten() {
        let Ok(length) = u16::try_from(id.len()) else {
            continue;
        };
        packed.extend_from_slice(&length.to_be_bytes());
        packed.extend_from_slice(&id);
    }
    Ok(packed)
}

/// How a member of the JSON form of WebAuthn options becomes a member of the options.
#[derive(Clone, Copy)]
enum JsonMember {
    /// Kept as it is.
    Copy,
    /// A base64url string that becomes a buffer.
    Bytes,
    /// A PublicKeyCredentialUserEntityJSON, whose id is base64url.
    User,
    /// A sequence of PublicKeyCredentialDescriptorJSON, whose ids are base64url.
    Descriptors,
    /// AuthenticationExtensionsClientInputsJSON, whose largeBlob.write, credBlob and prf values are base64url.
    Extensions,
    /// A DOMString whose dictionary default is the given value.
    StringWithDefault(&'static str),
    /// A sequence whose dictionary default is the empty sequence.
    SequenceWithDefault,
}

fn bytes_of_buffer(vm: &Vm, buffer: Gc<ArrayBuffer>) -> ThrowCompletionOr<Vec<u8>> {
    let rules = BufferSourceRules {
        allow_shared: false,
        allow_resizable: true,
    };
    Ok(copy_of_bytes(&to_buffer_source(vm, Value::from_object(buffer.upcast::<Object>()), &rules)?))
}

// https://w3c.github.io/webauthn/#base64url-encoding, without padding; padding is accepted when decoding.
fn decode_base64url(text: &str) -> Option<Vec<u8>> {
    let text = text.trim_end_matches('=');
    let mut bytes = Vec::with_capacity(text.len() * 3 / 4);
    let (mut accumulator, mut bits) = (0u32, 0u32);
    for character in text.bytes() {
        let value = match character {
            b'A'..=b'Z' => character - b'A',
            b'a'..=b'z' => character - b'a' + 26,
            b'0'..=b'9' => character - b'0' + 52,
            b'-' => 62,
            b'_' => 63,
            _ => return None,
        };
        accumulator = (accumulator << 6) | u32::from(value);
        bits += 6;
        if bits >= 8 {
            bits -= 8;
            bytes.push((accumulator >> bits) as u8);
        }
    }
    // A single leftover character cannot hold a whole byte.
    (bits < 6).then_some(bytes)
}

fn parse_options_from_json(
    cx: &mut CallContext,
    options: Value,
    dictionary_name: &str,
    members: &[(&str, JsonMember)],
) -> WebIdlResult<Value> {
    let vm = cx.vm();
    let realm = cx.realm();
    let Some(source) = dictionary_object(vm, options, dictionary_name)? else {
        return Err(Exception::type_error(&format!("{dictionary_name} must be an object")));
    };
    let new_object = || Object::create(vm, realm, Some(realm.intrinsics().object_prototype(vm)));
    let bytes = |value: Value| -> WebIdlResult<Value> {
        let text = utf8(&to_dom_string(vm, value)?);
        let Some(decoded) = decode_base64url(&text) else {
            return Err(dom_exception("EncodingError", "A member is not valid base64url"));
        };
        Ok(Value::from_object(ArrayBuffer::create_from_bytes(vm, realm, &decoded, ArrayBufferShared::No).upcast::<Object>()))
    };
    // Copies an object, turning its "id" member from base64url into a buffer.
    let with_bytes_id = |value: Value, required: &[&str]| -> WebIdlResult<Value> {
        let Some(entry) = dictionary_object(vm, value, dictionary_name)? else {
            return Err(Exception::type_error("A member must be an object"));
        };
        let copy = new_object();
        for name in ["id", "type", "name", "displayName", "transports"] {
            let key = PropertyKey::from_utf8(name);
            match dictionary_member(vm, Some(entry), &key)? {
                Some(member) => {
                    let member = if name == "id" { bytes(member)? } else { member };
                    copy.create_data_property(vm, &key, member, None, None)?;
                },
                None if required.contains(&name) => {
                    return Err(Exception::type_error(&format!("The member {name} is required")));
                },
                None => {},
            }
        }
        Ok(Value::from_object(copy))
    };

    let result = new_object();
    for (name, kind) in members {
        let key = PropertyKey::from_utf8(name);
        let Some(member) = dictionary_member(vm, Some(source), &key)? else {
            if matches!(kind, JsonMember::Bytes | JsonMember::User) || (*name == "rp" || *name == "pubKeyCredParams") {
                return Err(Exception::type_error(&format!("The member {name} is required")));
            }
            let default = match kind {
                JsonMember::StringWithDefault(default) => {
                    Value::from_string(PrimitiveString::create_from_utf8(vm, default))
                },
                JsonMember::SequenceWithDefault => {
                    Value::from_object(Array::create_from(vm, realm, &[]).upcast::<Object>())
                },
                _ => continue,
            };
            result.create_data_property(vm, &key, default, None, None)?;
            continue;
        };
        let converted = match kind {
            JsonMember::Copy | JsonMember::StringWithDefault(_) | JsonMember::SequenceWithDefault => member,
            JsonMember::Extensions => extension_inputs_from_json(vm, realm, member, &bytes)?,
            JsonMember::Bytes => bytes(member)?,
            JsonMember::User => with_bytes_id(member, &["id", "name", "displayName"])?,
            JsonMember::Descriptors => {
                let entries = sequence_from_js(vm, member, Vec::new(), Ok)?;
                let mut converted = Vec::with_capacity(entries.len());
                for entry in entries {
                    converted.push(with_bytes_id(entry, &["id", "type"])?);
                }
                Value::from_object(Array::create_from(vm, realm, &converted).upcast::<Object>())
            },
        };
        result.create_data_property(vm, &key, converted, None, None)?;
    }
    Ok(Value::from_object(result))
}

/// A required member of the options of a signal method, besides rpId.
enum SignalMember {
    String,
    Base64Url,
    Base64UrlSequence,
}

/// https://w3c.github.io/webauthn/#sctn-signal-methods
/// Checks the options of a signal method: each base64url member must decode, and the RP ID must be the site of the
/// page, https://w3c.github.io/webauthn/#sctn-validating-relation-origin. The browser's own passkeys are not changed by
/// a signal yet, which getClientCapabilities() tells the site, so a valid signal is answered without effect, as an
/// authenticator that does not support it would.
fn signal_credential_change(cx: &CallContext, options: Value, dictionary_name: &str, members: &[(&str, SignalMember)]) -> WebIdlPromise {
    let vm = cx.vm();
    let realm = cx.realm();
    let check = || -> WebIdlResult<()> {
        let Some(source) = dictionary_object(vm, options, dictionary_name)? else {
            return Err(Exception::type_error(&format!("{dictionary_name} must be an object")));
        };
        let required = |name: &str| -> WebIdlResult<Value> {
            dictionary_member(vm, Some(source), &PropertyKey::from_utf8(name))?
                .ok_or_else(|| Exception::type_error(&format!("The member {name} is required")))
        };
        let decodes = |value: Value| -> WebIdlResult<()> {
            match decode_base64url(&utf8(&to_dom_string(vm, value)?)) {
                Some(_) => Ok(()),
                None => Err(Exception::type_error("A member is not valid base64url")),
            }
        };
        let rp_id = to_dom_string(vm, required("rpId")?)?;
        for (name, kind) in members {
            let member = required(name)?;
            match kind {
                SignalMember::String => {
                    to_dom_string(vm, member)?;
                },
                SignalMember::Base64Url => decodes(member)?,
                SignalMember::Base64UrlSequence => {
                    for entry in sequence_from_js(vm, member, Vec::new(), Ok)? {
                        decodes(entry)?;
                    }
                },
            }
        }
        // https://w3c.github.io/webauthn/#sctn-signal-methods: "If the result of the asynchronous RP ID validation
        // algorithm with rpId is a rejection, reject with a SecurityError."
        let origin = relevant_settings_object(realm.global_object()).origin();
        let is_valid = match &origin {
            Origin::Tuple { host, .. } => is_a_registrable_domain_suffix_of_or_is_equal_to(&rp_id, host),
            Origin::Opaque { .. } => false,
        };
        if !is_valid {
            return Err(dom_exception("SecurityError", "The relying party ID is not a registrable domain suffix of the origin"));
        }
        Ok(())
    };
    match check() {
        Ok(()) => create_resolved_promise(vm, realm, Value::UNDEFINED),
        Err(exception) => create_rejected_promise_from_exception(vm, realm, exception),
    }
}

/// https://w3c.github.io/webauthn/#dictdef-authenticationextensionsclientinputsjson
/// Copies the extension inputs, turning the members that are buffers in AuthenticationExtensionsClientInputs from
/// base64url into buffers: largeBlob.write, credBlob, and the first and second salts of prf.eval and of each entry of
/// prf.evalByCredential. Other members are kept as they are, so that an extension the browser does not know is ignored
/// later rather than lost here.
fn extension_inputs_from_json(
    vm: &Vm,
    realm: Gc<Realm>,
    value: Value,
    bytes: &dyn Fn(Value) -> WebIdlResult<Value>,
) -> WebIdlResult<Value> {
    let new_object = || Object::create(vm, realm, Some(realm.intrinsics().object_prototype(vm)));
    let Some(source) = dictionary_object(vm, value, "AuthenticationExtensionsClientInputsJSON")? else {
        return Ok(Value::from_object(new_object()));
    };
    // Copies every enumerable own member of an object, converting the members named in `buffers`.
    let copy_with = |object: Gc<Object>,
                     convert: &dyn Fn(&str, Value) -> WebIdlResult<Value>|
     -> WebIdlResult<Gc<Object>> {
        let copy = new_object();
        let keys = object.enumerable_own_property_names(vm, PropertyKind::Key)?;
        for index in 0..keys.len() {
            let key_value = keys.get(index).expect("the index is in the list");
            if !key_value.is_string() {
                continue;
            }
            let name = utf8(&key_value.as_string().utf16_string());
            let key = PropertyKey::from_value(vm, key_value)?;
            let member = object.get(vm, &key)?;
            if member.is_undefined() {
                continue;
            }
            copy.create_data_property(vm, &key, convert(&name, member)?, None, None)?;
        }
        Ok(copy)
    };
    let object_of = |member: Value| -> WebIdlResult<Gc<Object>> {
        match dictionary_object(vm, member, "AuthenticationExtensionsClientInputsJSON")? {
            Some(object) => Ok(object),
            None => Ok(new_object()),
        }
    };
    // https://w3c.github.io/webauthn/#dictdef-authenticationextensionsprfvaluesjson
    let prf_values = |member: Value| -> WebIdlResult<Value> {
        let values = object_of(member)?;
        let Some(first) = dictionary_member(vm, Some(values), &PropertyKey::from_utf8("first"))? else {
            return Err(Exception::type_error("The member first is required"));
        };
        let copy = new_object();
        copy.create_data_property(vm, &PropertyKey::from_utf8("first"), bytes(first)?, None, None)?;
        if let Some(second) = dictionary_member(vm, Some(values), &PropertyKey::from_utf8("second"))? {
            copy.create_data_property(vm, &PropertyKey::from_utf8("second"), bytes(second)?, None, None)?;
        }
        Ok(Value::from_object(copy))
    };
    let copy = copy_with(source, &|name, member| match name {
        "credBlob" => bytes(member),
        "largeBlob" => Ok(Value::from_object(copy_with(object_of(member)?, &|name, member| {
            if name == "write" { bytes(member) } else { Ok(member) }
        })?)),
        "prf" => Ok(Value::from_object(copy_with(object_of(member)?, &|name, member| match name {
            "eval" => prf_values(member),
            "evalByCredential" => Ok(Value::from_object(copy_with(object_of(member)?, &|_, entry| prf_values(entry))?)),
            _ => Ok(member),
        })?)),
        _ => Ok(member),
    })?;
    Ok(Value::from_object(copy))
}

fn dom_exception(name: &'static str, message: &str) -> Exception {
    Exception::Dom(name, Utf16String::from_utf8(message))
}

/// https://w3c.github.io/webauthn/#enumdef-userverificationrequirement
/// As LibWeb takes it: 0 for discouraged, 1 for preferred, 2 for required. An unknown value counts as preferred.
fn user_verification_requirement(requirement: &Utf16String) -> u8 {
    match utf8(requirement).as_str() {
        "discouraged" => 0,
        "required" => 2,
        _ => 1,
    }
}

fn run_ceremony(cx: &mut CallContext, promise: WebIdlPromise, options: &WebAuthnOptionsAbi<'_>, signal: Option<Ref<AbortSignal>>) {
    let vm = cx.vm();
    let Some(window) = window_from_global_object(cx.realm().global_object()) else {
        reject_promise_with_exception(vm, promise, dom_exception("NotAllowedError", "Passkeys are only available in a window"));
        return;
    };

    // https://w3c.github.io/webauthn/#sctn-createCredential step 22 and #sctn-getAssertion step 20: a signal that is
    // already aborted ends the request with its abort reason.
    if let Some(signal) = &signal
        && signal.aborted()
    {
        reject_promise_with_exception(vm, promise, Exception::from(Throw::new(signal.reason())));
        return;
    }

    let request = WEBAUTHN_REQUEST_CLASS.allocate(vm, |_| WebAuthnRequest {
        promise,
        realm: cx.realm(),
        asked_for_appid: options.has_appid,
        signal: GcRefCell::new(None),
        signal_algorithm_id: Cell::new(None),
        ceremony_id: Cell::new(0),
    });
    // SAFETY: The window and the cell are live; LibWeb keeps the cell until it completes the request.
    let ceremony_id = unsafe { web_webauthn_run_ceremony(window.as_ptr(), request.as_ptr().cast(), options) };
    let Some(signal) = signal.filter(|_| ceremony_id != 0) else {
        return;
    };
    request.ceremony_id.set(ceremony_id);

    // When the signal aborts while the ceremony runs, the authenticator's prompt closes and the promise is rejected
    // with the signal's abort reason; a passkey the user would confirm afterwards is never made or used.
    let abort_algorithm = NativeFunction::create(
        vm,
        request,
        |vm: &Vm, request: &Gc<EmbedderCell<WebAuthnRequest>>| {
            let ceremony_id = request.ceremony_id.replace(0);
            let Some(signal) = request.signal.borrow_mut(vm).take() else {
                return Ok(Value::UNDEFINED);
            };
            request.signal_algorithm_id.set(None);
            if ceremony_id != 0
                && let Some(window) = window_from_global_object(request.realm.global_object())
            {
                // SAFETY: The window is live.
                unsafe { web_webauthn_abort_ceremony(window.as_ptr(), ceremony_id) };
            }
            reject_promise_with_exception(vm, request.promise, Exception::from(Throw::new(signal.reason())));
            Ok(Value::UNDEFINED)
        },
        0,
        &PropertyKey::from_utf8(""),
        Some(cx.realm()),
        None,
        None,
    );
    let algorithm_id = signal.add_abort_algorithm(vm, AbortAlgorithm::Rust(abort_algorithm));
    request.signal_algorithm_id.set(algorithm_id);
    *request.signal.borrow_mut(vm) = Some(signal);
}

// https://w3c.github.io/webauthn/#sctn-createCredential
pub(crate) fn create_a_public_key_credential(
    cx: &mut CallContext,
    promise: WebIdlPromise,
    options: PublicKeyCredentialCreationOptions,
    signal: Option<Ref<AbortSignal>>,
) {
    // 3. If the length of options.user.id is not between 1 and 64 bytes (inclusive) then throw a TypeError.
    let user_id = copy_of_bytes(&options.user.id);
    if user_id.is_empty() || user_id.len() > 64 {
        reject_promise_with_exception(
            cx.vm(),
            promise,
            Exception::TypeError(Utf16String::from_utf8("The user ID must be between 1 and 64 bytes long")),
        );
        return;
    }

    // 10. If options.pubKeyCredParams’s size is zero, ES256 and RS256 are wanted; otherwise only the listed algorithms.
    let supports_es256 = options.pub_key_cred_params.is_empty()
        || options
            .pub_key_cred_params
            .iter()
            .any(|parameters| utf8(&parameters.r#type) == "public-key" && parameters.alg == -7);

    let wants_cross_platform = options
        .authenticator_selection
        .as_ref()
        .and_then(|selection| selection.authenticator_attachment.as_ref())
        .is_some_and(|attachment| utf8(attachment) == "cross-platform");

    let rp_id = options.rp.id.as_ref().map(utf8);
    let rp_name = utf8(&options.rp.parent.name);
    let user_name = utf8(&options.user.parent.name);
    let user_display_name = utf8(&options.user.display_name);
    let challenge = copy_of_bytes(&options.challenge);
    let excluded = match pack_credential_ids(cx.vm(), options.exclude_credentials) {
        Ok(excluded) => excluded,
        Err(error) => {
            reject_promise_with_exception(cx.vm(), promise, Exception::from(error));
            return;
        }
    };

    let abi = WebAuthnOptionsAbi {
        is_create: true,
        rp_id: ak::Span::new(rp_id.as_deref().unwrap_or("").as_bytes()),
        has_rp_id: rp_id.is_some(),
        rp_name: ak::Span::new(rp_name.as_bytes()),
        user_id: ak::Span::new(&user_id),
        user_name: ak::Span::new(user_name.as_bytes()),
        user_display_name: ak::Span::new(user_display_name.as_bytes()),
        challenge: ak::Span::new(&challenge),
        supports_es256,
        wants_cross_platform,
        timeout_ms: options.timeout.unwrap_or(0),
        credential_ids: ak::Span::new(&excluded),
        user_verification: options
            .authenticator_selection
            .as_ref()
            .map_or(1, |selection| user_verification_requirement(&selection.user_verification)),
        appid: ak::Span::default(),
        has_appid: false,
        conditional: false,
    };
    run_ceremony(cx, promise, &abi, signal);
}

// https://w3c.github.io/webauthn/#sctn-getAssertion
pub(crate) fn get_a_public_key_credential(
    cx: &mut CallContext,
    promise: WebIdlPromise,
    options: PublicKeyCredentialRequestOptions,
    conditional: bool,
    signal: Option<Ref<AbortSignal>>,
) {
    let rp_id = options.rp_id.as_ref().map(utf8);
    let challenge = copy_of_bytes(&options.challenge);
    let allowed = match pack_credential_ids(cx.vm(), options.allow_credentials) {
        Ok(allowed) => allowed,
        Err(error) => {
            reject_promise_with_exception(cx.vm(), promise, Exception::from(error));
            return;
        }
    };

    static APPID_KEY: LazyLock<PropertyKey> = LazyLock::new(|| PropertyKey::from_utf8("appid"));
    let appid = match options.extensions.filter(|extensions| !extensions.is_undefined()) {
        Some(extensions) => {
            let read = || -> ThrowCompletionOr<Option<String>> {
                let object = dictionary_object(cx.vm(), extensions, "AuthenticationExtensionsClientInputs")?;
                match dictionary_member(cx.vm(), object, &APPID_KEY)? {
                    Some(member) => Ok(Some(utf8(&to_dom_string(cx.vm(), member)?))),
                    None => Ok(None),
                }
            };
            match read() {
                Ok(appid) => appid,
                Err(error) => {
                    reject_promise_with_exception(cx.vm(), promise, Exception::from(error));
                    return;
                }
            }
        }
        None => None,
    };

    let abi = WebAuthnOptionsAbi {
        is_create: false,
        rp_id: ak::Span::new(rp_id.as_deref().unwrap_or("").as_bytes()),
        has_rp_id: rp_id.is_some(),
        rp_name: ak::Span::default(),
        user_id: ak::Span::default(),
        user_name: ak::Span::default(),
        user_display_name: ak::Span::default(),
        challenge: ak::Span::new(&challenge),
        supports_es256: true,
        wants_cross_platform: false,
        timeout_ms: options.timeout.unwrap_or(0),
        credential_ids: ak::Span::new(&allowed),
        user_verification: user_verification_requirement(&options.user_verification),
        appid: ak::Span::new(appid.as_deref().unwrap_or("").as_bytes()),
        has_appid: appid.is_some(),
        conditional,
    };
    run_ceremony(cx, promise, &abi, signal);
}

fn base64url(bytes: &[u8]) -> String {
    const ALPHABET: &[u8; 64] = b"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    let mut encoded = String::with_capacity(bytes.len().div_ceil(3) * 4);
    for chunk in bytes.chunks(3) {
        let value = chunk.iter().enumerate().fold(0u32, |value, (index, byte)| value | (u32::from(*byte) << (16 - 8 * index)));
        for index in 0..=chunk.len() {
            encoded.push(char::from(ALPHABET[((value >> (18 - 6 * index)) & 0x3f) as usize]));
        }
    }
    encoded
}

fn complete_request(vm: &Vm, request: Gc<EmbedderCell<WebAuthnRequest>>, result: &WebAuthnResultAbi<'_>) {
    request.ceremony_id.set(0);
    request.forget_signal(vm);
    let promise = request.promise;
    let realm = request.realm;

    let error = result.error.as_slice();
    if !error.is_empty() {
        let name = match error {
            b"NotSupportedError" => "NotSupportedError",
            b"SecurityError" => "SecurityError",
            b"InvalidStateError" => "InvalidStateError",
            b"AbortError" => "AbortError",
            _ => "NotAllowedError",
        };
        let message = match name {
            "NotSupportedError" => "The browser's authenticator supports none of the requested algorithms",
            "SecurityError" => "The relying party ID is not a registrable domain suffix of the origin",
            "InvalidStateError" => "A passkey for this account already exists",
            _ => "The request was not allowed by the user or timed out",
        };
        reject_promise_with_exception(vm, promise, dom_exception(name, message));
        return;
    }

    let buffer = |bytes: ak::Span<'_, u8>| ArrayBuffer::create_from_bytes(vm, realm, bytes.as_slice(), ArrayBufferShared::No);
    let raw_id = buffer(result.credential_id);
    let base_response = AuthenticatorResponse::new(buffer(result.client_data_json));

    let response = if result.attestation_object.as_slice().is_empty() {
        let user_handle = result.has_user_handle.then(|| buffer(result.user_handle));
        let assertion = AuthenticatorAssertionResponse::new(
            base_response,
            buffer(result.authenticator_data),
            buffer(result.signature),
            user_handle,
        );
        AnyAuthenticatorResponse::AuthenticatorAssertionResponse(allocate(vm, |_| assertion))
    } else {
        let attestation = AuthenticatorAttestationResponse::new(
            base_response,
            buffer(result.attestation_object),
            result.authenticator_data.as_slice().to_vec(),
            result.public_key.as_slice().to_vec(),
            -7,
        );
        AnyAuthenticatorResponse::AuthenticatorAttestationResponse(allocate(vm, |_| attestation))
    };

    let id = UsvString::from_ascii(base64url(result.credential_id.as_slice()).as_bytes());
    let appid_used = request.asked_for_appid.then_some(result.appid_used);
    let credential: Ref<PublicKeyCredential> = allocate(vm, |_| PublicKeyCredential {
        credential: Credential::new(id, "public-key"),
        raw_id,
        response,
        cross_platform: result.cross_platform,
        appid_used,
    });

    let cx = CallContext::new(vm, realm);
    resolve_promise(vm, promise, Value::from_object(wrap(&cx, credential)));
}

/// Completes a WebAuthn ceremony that LibWeb ran for the request.
///
/// # Safety
/// The caller passes the live VM and the live cell of a request.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn web_rust_webauthn_complete(vm: *mut c_void, request: *mut c_void, result: &WebAuthnResultAbi<'_>) {
    // SAFETY: The caller passes the live VM and the live cell of a request.
    let (vm, request) = unsafe {
        (
            &*vm.cast::<Vm>(),
            WEBAUTHN_REQUEST_CLASS
                .downcast(NonNull::new(request).expect("LibWeb passes the request"))
                .expect("LibWeb passes a WebAuthnRequest"),
        )
    };
    // NB: The answer arrives from the UI process, with no script running.
    let realm = request.realm;
    with_temporary_execution_context(realm, || complete_request(vm, request, result));
}
