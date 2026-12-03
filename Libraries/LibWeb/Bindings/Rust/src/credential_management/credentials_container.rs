/*
 * Copyright (c) 2025, Altomani Gianluca <altomanigianluca@gmail.com>
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! CredentialsContainer, https://w3c.github.io/webappsec-credential-management/#credentialscontainer

use core::ffi::c_void;

use ak::Utf16String;
use libjs_rust::api::{Throw, Trace, Value, Vm};

use super::credential::{AnyCredential, CredentialMediationRequirement};
use super::federated_credential::{FederatedCredentialInit, FederatedCredentialRequestOptions};
use super::password_credential::PasswordCredentialInit;
use super::public_key_credential::{
    PublicKeyCredentialCreationOptions, PublicKeyCredentialRequestOptions, create_a_public_key_credential,
    get_a_public_key_credential,
};
use crate::bindings::global_object::window_from_global_object;
use crate::bindings::interface::{Ref, Wrappable, allocate, cell_into_abi};
use crate::bindings::promise::{WebIdlPromise, reject_promise_with_exception, resolve_promise};
use crate::bindings::{CallContext, Exception, WebIdlResult};
use crate::dom::abort_signal::AbortSignal;

/// https://w3c.github.io/webappsec-credential-management/#dictdef-credentialrequestoptions
pub(crate) struct CredentialRequestOptions {
    pub(crate) federated: Option<FederatedCredentialRequestOptions>,
    pub(crate) mediation: CredentialMediationRequirement,
    pub(crate) password: bool,
    pub(crate) public_key: Option<PublicKeyCredentialRequestOptions>,
    pub(crate) signal: Option<Ref<AbortSignal>>,
}

/// https://w3c.github.io/webappsec-credential-management/#dictdef-credentialcreationoptions
#[expect(dead_code, reason = "create() only reads the public key options yet")]
pub(crate) struct CredentialCreationOptions {
    pub(crate) federated: Option<FederatedCredentialInit>,
    pub(crate) mediation: CredentialMediationRequirement,
    pub(crate) password: Option<PasswordCredentialInit>,
    pub(crate) public_key: Option<PublicKeyCredentialCreationOptions>,
    pub(crate) signal: Option<Ref<AbortSignal>>,
}

#[derive(Trace)]
#[gc(crate = libjs_rust)]
pub(crate) struct CredentialsContainer;

impl Wrappable for CredentialsContainer {}

/// Password and federated credentials are not offered to sites; they are kept in the browser's own password manager.
fn reject_not_supported_promise(vm: &Vm, promise: WebIdlPromise, operation: &str) {
    let message = format!("{operation} is only supported for public key credentials");
    reject_promise_with_exception(vm, promise, Exception::Dom("NotSupportedError", Utf16String::from_utf8(&message)));
}

impl CredentialsContainer {
    // https://w3c.github.io/webappsec-credential-management/#dom-credentialscontainer-get
    pub(crate) fn get(
        &self,
        cx: &mut CallContext,
        promise: WebIdlPromise,
        options: CredentialRequestOptions,
    ) -> WebIdlResult<()> {
        // 1-2. If the signal is already aborted, reject with its abort reason.
        if let Some(signal) = &options.signal
            && signal.aborted()
        {
            reject_promise_with_exception(cx.vm(), promise, Exception::from(Throw::new(signal.reason())));
            return Ok(());
        }

        // 3-5. The credential types asked for must be known, and public key credentials cannot be combined with others.
        let asks_for_stored_login = options.password || options.federated.is_some();
        match (asks_for_stored_login, options.public_key) {
            (false, None) | (true, Some(_)) => {
                reject_not_supported_promise(cx.vm(), promise, "get() without a known credential type");
            },
            (false, Some(public_key)) => {
                let conditional = matches!(options.mediation, CredentialMediationRequirement::Conditional);
                get_a_public_key_credential(cx, promise, public_key, conditional);
            },
            (true, None) => {
                // NB: Saved logins stay in the browser's own password manager and are never handed to a site, so no
                //     credential matches: A silent request ends with null, and any other one needs a user activation
                //     first, as the spec's credential chooser would.
                let has_activation = window_from_global_object(cx.realm().global_object())
                    .is_some_and(|window| window.has_transient_activation());
                if matches!(options.mediation, CredentialMediationRequirement::Silent) || has_activation {
                    resolve_promise(cx.vm(), promise, Value::NULL);
                } else {
                    reject_promise_with_exception(
                        cx.vm(),
                        promise,
                        Exception::Dom("NotAllowedError", Utf16String::from_utf8("get() needs a user activation")),
                    );
                }
            },
        }
        Ok(())
    }

    // https://w3c.github.io/webappsec-credential-management/#dom-credentialscontainer-store
    pub(crate) fn store(&self, cx: &mut CallContext, promise: WebIdlPromise, _: AnyCredential) -> WebIdlResult<()> {
        reject_not_supported_promise(cx.vm(), promise, "store()");
        Ok(())
    }

    // https://w3c.github.io/webappsec-credential-management/#dom-credentialscontainer-create
    pub(crate) fn create(
        &self,
        cx: &mut CallContext,
        promise: WebIdlPromise,
        options: CredentialCreationOptions,
    ) -> WebIdlResult<()> {
        if let Some(public_key) = options.public_key {
            create_a_public_key_credential(cx, promise, public_key);
            return Ok(());
        }
        reject_not_supported_promise(cx.vm(), promise, "create()");
        Ok(())
    }

    // https://w3c.github.io/webappsec-credential-management/#dom-credentialscontainer-preventsilentaccess
    pub(crate) fn prevent_silent_access(&self, cx: &mut CallContext, promise: WebIdlPromise) -> WebIdlResult<()> {
        // NB: No credential is ever handed out silently, so there is nothing to turn off.
        resolve_promise(cx.vm(), promise, Value::UNDEFINED);
        Ok(())
    }
}

/// # Safety
///
/// The VM must be live.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn web_rust_credentials_container_create(vm: *const c_void) -> *mut c_void {
    // SAFETY: The caller passes a live VM.
    let vm = unsafe { &*vm.cast::<Vm>() };
    cell_into_abi(allocate(vm, |_| CredentialsContainer))
}
