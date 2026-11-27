/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! AuthenticatorResponse, https://w3c.github.io/webauthn/#authenticatorresponse

use libjs_rust::api::{ArrayBuffer, Gc, ThrowCompletionOr, Trace, Value};

use super::authenticator_assertion_response::AuthenticatorAssertionResponse;
use super::authenticator_attestation_response::AuthenticatorAttestationResponse;
use crate::bindings::conversions::ToJs;
use crate::bindings::interface::{Ref, Wrappable};
use crate::bindings::{CallContext, WebIdlResult};

#[derive(Trace)]
#[gc(crate = libjs_rust)]
pub(crate) struct AuthenticatorResponse {
    client_data_json: Gc<ArrayBuffer>,
}

impl Wrappable for AuthenticatorResponse {}

impl AuthenticatorResponse {
    pub(crate) fn new(client_data_json: Gc<ArrayBuffer>) -> Self {
        Self { client_data_json }
    }

    // https://w3c.github.io/webauthn/#dom-authenticatorresponse-clientdatajson
    pub(crate) fn client_data_json(&self, _: &mut CallContext) -> WebIdlResult<Gc<ArrayBuffer>> {
        Ok(self.client_data_json)
    }
}

#[derive(Clone, Copy, Trace)]
#[gc(crate = libjs_rust)]
pub(crate) enum AnyAuthenticatorResponse {
    #[expect(dead_code, reason = "every response is an attestation or an assertion")]
    AuthenticatorResponse(Ref<AuthenticatorResponse>),
    AuthenticatorAttestationResponse(Ref<AuthenticatorAttestationResponse>),
    AuthenticatorAssertionResponse(Ref<AuthenticatorAssertionResponse>),
}

impl ToJs for AnyAuthenticatorResponse {
    fn to_js(self, cx: &CallContext) -> ThrowCompletionOr<Value> {
        match self {
            Self::AuthenticatorResponse(response) => response.to_js(cx),
            Self::AuthenticatorAttestationResponse(response) => response.to_js(cx),
            Self::AuthenticatorAssertionResponse(response) => response.to_js(cx),
        }
    }
}
