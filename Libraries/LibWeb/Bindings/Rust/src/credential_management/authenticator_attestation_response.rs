/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! AuthenticatorAttestationResponse, https://w3c.github.io/webauthn/#authenticatorattestationresponse

use ak::Utf16String;
use libjs_rust::api::{ArrayBuffer, ArrayBufferShared, Gc, Trace};

use super::authenticator_response::AuthenticatorResponse;
use crate::bindings::interface::{Inherits, Wrappable};
use crate::bindings::{CallContext, WebIdlResult};

#[derive(Trace)]
#[gc(crate = libjs_rust)]
pub(crate) struct AuthenticatorAttestationResponse {
    response: AuthenticatorResponse,
    attestation_object: Gc<ArrayBuffer>,
    #[gc(untraced)]
    authenticator_data: Vec<u8>,
    #[gc(untraced)]
    public_key: Vec<u8>,
    #[gc(untraced)]
    public_key_algorithm: i64,
}

impl Wrappable for AuthenticatorAttestationResponse {}

impl Inherits<AuthenticatorResponse> for AuthenticatorAttestationResponse {
    fn parent(&self) -> &AuthenticatorResponse {
        &self.response
    }
}

impl AuthenticatorAttestationResponse {
    pub(crate) fn new(
        response: AuthenticatorResponse,
        attestation_object: Gc<ArrayBuffer>,
        authenticator_data: Vec<u8>,
        public_key: Vec<u8>,
        public_key_algorithm: i64,
    ) -> Self {
        Self {
            response,
            attestation_object,
            authenticator_data,
            public_key,
            public_key_algorithm,
        }
    }

    // https://w3c.github.io/webauthn/#dom-authenticatorattestationresponse-attestationobject
    pub(crate) fn attestation_object(&self, _: &mut CallContext) -> WebIdlResult<Gc<ArrayBuffer>> {
        Ok(self.attestation_object)
    }

    // https://w3c.github.io/webauthn/#dom-authenticatorattestationresponse-gettransports
    pub(crate) fn get_transports(&self, _: &mut CallContext) -> WebIdlResult<Vec<Utf16String>> {
        // NB: The browser's own authenticator is reached inside the browser.
        Ok(vec![Utf16String::from_utf8("internal")])
    }

    // https://w3c.github.io/webauthn/#dom-authenticatorattestationresponse-getauthenticatordata
    pub(crate) fn get_authenticator_data(&self, cx: &mut CallContext) -> WebIdlResult<Gc<ArrayBuffer>> {
        Ok(ArrayBuffer::create_from_bytes(cx.vm(), cx.realm(), &self.authenticator_data, ArrayBufferShared::No))
    }

    // https://w3c.github.io/webauthn/#dom-authenticatorattestationresponse-getpublickey
    pub(crate) fn get_public_key(&self, cx: &mut CallContext) -> WebIdlResult<Option<Gc<ArrayBuffer>>> {
        Ok(Some(ArrayBuffer::create_from_bytes(cx.vm(), cx.realm(), &self.public_key, ArrayBufferShared::No)))
    }

    // https://w3c.github.io/webauthn/#dom-authenticatorattestationresponse-getpublickeyalgorithm
    pub(crate) fn get_public_key_algorithm(&self, _: &mut CallContext) -> WebIdlResult<i64> {
        Ok(self.public_key_algorithm)
    }
}
