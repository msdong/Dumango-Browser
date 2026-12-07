/*
 * Copyright (c) 2025, Altomani Gianluca <altomanigianluca@gmail.com>
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

//! CredentialsContainer, https://w3c.github.io/webappsec-credential-management/#credentialscontainer

use core::ffi::c_void;

use ak::Utf16String;
use libjs_rust::api::{Throw, Trace, Value, Vm, Visitor};

use super::credential::{AnyCredential, CredentialMediationRequirement};
use super::federated_credential::{FederatedCredentialInit, FederatedCredentialRequestOptions};
use super::federated_credential::FederatedCredential;
use super::password_credential::{PasswordCredential, PasswordCredentialInit};
use super::public_key_credential::{
    PublicKeyCredentialCreationOptions, PublicKeyCredentialRequestOptions, create_a_public_key_credential,
    get_a_public_key_credential, pack_credential_ids,
};
use crate::bindings::environment_settings_object::relevant_settings_object;
use crate::bindings::global_object::window_from_global_object;
use crate::bindings::interface::{Ref, Wrappable, allocate, cell_into_abi, with_temporary_execution_context, wrap};
use crate::bindings::promise::{
    TaskSource, WebIdlPromise, promise_realm, queue_a_global_task, reject_promise_with_exception, resolve_promise,
};
use crate::bindings::{CallContext, Exception, WebIdlResult};
use crate::dom::abort_signal::AbortSignal;

/// https://w3c.github.io/webappsec-credential-management/#dictdef-credentialrequestoptions
pub(crate) struct CredentialRequestOptions {
    pub(crate) federated: Option<FederatedCredentialRequestOptions>,
    pub(crate) mediation: CredentialMediationRequirement,
    pub(crate) password: bool,
    pub(crate) public_key: Option<PublicKeyCredentialRequestOptions>,
    pub(crate) signal: Option<Ref<AbortSignal>>,
    pub(crate) otp: Option<Value>,
    pub(crate) identity: Option<Value>,
}

/// https://w3c.github.io/webappsec-credential-management/#dictdef-credentialcreationoptions
#[expect(dead_code, reason = "create() reads no mediation, as no credential it makes is stored")]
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

/// How a request that needs no authenticator ends.
#[derive(Clone, Copy)]
enum Outcome {
    /// Resolved with the value it carries.
    Resolve,
    /// get() asks for no credential type the browser knows, or mixes public key credentials with others.
    UnknownGetTypes,
    /// create() asks for no credential type, or for more than one.
    UnknownCreateTypes,
    /// get() of a stored login without a user activation.
    NeedsActivation,
}

// SAFETY: An outcome holds no cells.
unsafe impl Trace for Outcome {
    fn trace(&self, _: &mut Visitor) {}
}

/// https://w3c.github.io/webappsec-credential-management/#algorithm-request
/// The steps after the first ones run in parallel, so the promise settles in a task. A signal that aborts before then
/// rejects it with its abort reason, as https://w3c.github.io/webappsec-credential-management/#abortsignal-integration
/// has it.
fn settle_in_task(cx: &CallContext, promise: WebIdlPromise, signal: Option<Ref<AbortSignal>>, outcome: Outcome, value: Value) {
    queue_a_global_task(
        cx.vm(),
        cx.realm().global_object(),
        TaskSource::DOMManipulation,
        (promise, signal, outcome, value),
        |vm, (promise, signal, outcome, value)| {
            with_temporary_execution_context(promise_realm(promise), || {
                if let Some(signal) = signal
                    && signal.aborted()
                {
                    reject_promise_with_exception(vm, promise, Exception::from(Throw::new(signal.reason())));
                    return;
                }
                match outcome {
                    Outcome::Resolve => resolve_promise(vm, promise, value),
                    Outcome::UnknownGetTypes => {
                        reject_not_supported_promise(vm, promise, "get() without a known credential type");
                    },
                    Outcome::UnknownCreateTypes => {
                        reject_not_supported_promise(vm, promise, "create() without exactly one known credential type");
                    },
                    Outcome::NeedsActivation => reject_promise_with_exception(
                        vm,
                        promise,
                        Exception::Dom("NotAllowedError", Utf16String::from_utf8("get() needs a user activation")),
                    ),
                }
            });
        },
    );
}

/// https://w3c.github.io/webappsec-credential-management/#algorithm-request step 10 and its siblings: a document of an
/// opaque origin, such as a sandboxed frame, has no site its credentials could belong to.
fn origin_is_opaque(cx: &CallContext) -> bool {
    relevant_settings_object(cx.realm().global_object()).origin().is_opaque()
}

fn reject_opaque_origin(vm: &Vm, promise: WebIdlPromise) {
    reject_promise_with_exception(
        vm,
        promise,
        Exception::Dom("SecurityError", Utf16String::from_utf8("Credentials are not available to an opaque origin")),
    );
}

impl CredentialsContainer {
    // https://w3c.github.io/webappsec-credential-management/#dom-credentialscontainer-get
    pub(crate) fn get(
        &self,
        cx: &mut CallContext,
        promise: WebIdlPromise,
        options: CredentialRequestOptions,
    ) -> WebIdlResult<()> {
        // NB: The credential descriptors are converted from their IDL value before any step runs, as the binding of
        //     a dictionary member would do it, so a bad one rejects even a request whose signal is aborted.
        let allowed = match options.public_key.as_ref().map(|public_key| pack_credential_ids(cx.vm(), public_key.allow_credentials)) {
            Some(Err(error)) => {
                reject_promise_with_exception(cx.vm(), promise, Exception::from(error));
                return Ok(());
            },
            Some(Ok(allowed)) => allowed,
            None => Vec::new(),
        };

        // 5. If the signal is already aborted, reject with its abort reason.
        if let Some(signal) = &options.signal
            && signal.aborted()
        {
            reject_promise_with_exception(cx.vm(), promise, Exception::from(Throw::new(signal.reason())));
            return Ok(());
        }

        // 6-8. The credential types asked for must be known, and public key credentials cannot be combined with others.
        //      Password and federated credentials may be asked for together; OTP and identity credentials are unknown.
        let asks_for_stored_login = options.password || options.federated.is_some();
        let asks_for_unknown_type = options.otp.is_some_and(|otp| !otp.is_undefined())
            || options.identity.is_some_and(|identity| !identity.is_undefined());
        let signal = options.signal;
        // 10. Every known type of credential is origin bound, so a document of an opaque origin gets none.
        if !asks_for_unknown_type && (asks_for_stored_login != options.public_key.is_some()) && origin_is_opaque(cx) {
            reject_opaque_origin(cx.vm(), promise);
            return Ok(());
        }
        match (asks_for_stored_login, options.public_key) {
            _ if asks_for_unknown_type => {
                settle_in_task(cx, promise, signal, Outcome::UnknownGetTypes, Value::UNDEFINED);
            },
            (false, None) | (true, Some(_)) => {
                settle_in_task(cx, promise, signal, Outcome::UnknownGetTypes, Value::UNDEFINED);
            },
            (false, Some(public_key)) => {
                let conditional = matches!(options.mediation, CredentialMediationRequirement::Conditional);
                get_a_public_key_credential(cx, promise, public_key, allowed, conditional, signal);
            },
            (true, None) => {
                // NB: Saved logins stay in the browser's own password manager and are never handed to a site, so no
                //     credential matches: A silent request ends with null, and any other one needs a user activation
                //     first, as the spec's credential chooser would.
                let has_activation = window_from_global_object(cx.realm().global_object())
                    .is_some_and(|window| window.has_transient_activation());
                if matches!(options.mediation, CredentialMediationRequirement::Silent) || has_activation {
                    settle_in_task(cx, promise, signal, Outcome::Resolve, Value::NULL);
                } else {
                    settle_in_task(cx, promise, signal, Outcome::NeedsActivation, Value::UNDEFINED);
                }
            },
        }
        Ok(())
    }

    // https://w3c.github.io/webappsec-credential-management/#dom-credentialscontainer-store
    pub(crate) fn store(&self, cx: &mut CallContext, promise: WebIdlPromise, _: AnyCredential) -> WebIdlResult<()> {
        // 4. Every known type of credential is origin bound, so a document of an opaque origin cannot store one.
        if origin_is_opaque(cx) {
            reject_opaque_origin(cx.vm(), promise);
            return Ok(());
        }
        // https://w3c.github.io/webauthn/#sctn-storeCredential
        // A public key credential cannot be stored: it lives in its authenticator, so its [[Store]] throws a
        // "NotSupportedError", as the default [[Store]] of the other credential types here does.
        // NB: A page does not write into the browser's password manager; the browser offers to save a login itself
        //     when the user signs in with a form.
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
        // NB: The credential descriptors are converted from their IDL value before any step runs (see get()).
        let excluded =
            match options.public_key.as_ref().map(|public_key| pack_credential_ids(cx.vm(), public_key.exclude_credentials)) {
                Some(Err(error)) => {
                    reject_promise_with_exception(cx.vm(), promise, Exception::from(error));
                    return Ok(());
                },
                Some(Ok(excluded)) => excluded,
                None => Vec::new(),
            };

        // 7-8. Exactly one known type of credential must be asked for.
        let types = usize::from(options.password.is_some())
            + usize::from(options.federated.is_some())
            + usize::from(options.public_key.is_some());
        if types != 1 {
            settle_in_task(cx, promise, options.signal, Outcome::UnknownCreateTypes, Value::UNDEFINED);
            return Ok(());
        }

        // 10. If the signal is already aborted, reject with its abort reason.
        if let Some(signal) = &options.signal
            && signal.aborted()
        {
            reject_promise_with_exception(cx.vm(), promise, Exception::from(Throw::new(signal.reason())));
            return Ok(());
        }

        // 12. Every known type of credential is origin bound, so a document of an opaque origin cannot create one.
        if origin_is_opaque(cx) {
            reject_opaque_origin(cx.vm(), promise);
            return Ok(());
        }

        if let Some(public_key) = options.public_key {
            create_a_public_key_credential(cx, promise, public_key, excluded, options.signal);
            return Ok(());
        }

        // https://w3c.github.io/webappsec-credential-management/#create-passwordcredential
        // https://w3c.github.io/webappsec-credential-management/#create-federatedcredential
        // NB: The credential is only made for the page, as its constructor would make it; nothing of it is stored.
        let credential = if let Some(password) = options.password {
            match password {
                PasswordCredentialInit::PasswordCredentialData(data) => PasswordCredential::construct_from_data(cx, data),
                PasswordCredentialInit::HTMLFormElement(form) => PasswordCredential::construct_from_form(cx, form),
            }
            .map(|credential| Value::from_object(wrap(cx, credential)))
        } else {
            let federated = options.federated.expect("one type of credential is asked for");
            FederatedCredential::construct(cx, federated).map(|credential| Value::from_object(wrap(cx, credential)))
        };
        match credential {
            Ok(credential) => settle_in_task(cx, promise, options.signal, Outcome::Resolve, credential),
            Err(exception) => reject_promise_with_exception(cx.vm(), promise, exception),
        }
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
