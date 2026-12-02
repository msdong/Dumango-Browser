/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Time.h>
#include <AK/Variant.h>
#include <LibCore/EventLoop.h>
#include <LibCore/System.h>
#include <LibThreading/ThreadPool.h>
#include <LibWebView/SecurityKey.h>

#if defined(AK_OS_LINUX) || defined(AK_OS_BSD_GENERIC)
#    include <dlfcn.h>
#    define HAS_LIBFIDO2 1
#elif defined(AK_OS_WINDOWS)
#    include <AK/ScopeGuard.h>
#    include <AK/Windows.h>
#    include <webauthn.h>
#endif

namespace WebView::SecurityKey {

void Cancellation::cancel()
{
    m_cancelled.store(true);
    MutexLocker locker(m_lock);
    if (m_device && m_cancel_device)
        m_cancel_device(m_device);
}

void Cancellation::attach_device(void* device, int (*cancel_device)(void*))
{
    MutexLocker locker(m_lock);
    m_device = device;
    m_cancel_device = cancel_device;
    // NB: A cancel that came while the device opened stops it at once.
    if (m_cancelled.load() && cancel_device)
        cancel_device(device);
}

void Cancellation::detach_device()
{
    MutexLocker locker(m_lock);
    m_device = nullptr;
    m_cancel_device = nullptr;
}

#if defined(HAS_LIBFIDO2)

// NB: libfido2 is loaded when it is first needed, so that the browser neither needs its headers to build nor the
//     library to run. These are the few functions of its stable C interface that an assertion takes.
namespace {

constexpr int FIDO_OK = 0;
constexpr int FIDO_ERR_RX = -2;
constexpr int FIDO_ERR_USER_PRESENCE_REQUIRED = -8;
constexpr int FIDO_ERR_USER_ACTION_TIMEOUT = 0x2f;
constexpr int FIDO_ERR_KEEPALIVE_CANCEL = 0x2d;
constexpr int FIDO_ERR_ACTION_TIMEOUT = 0x3a;
constexpr int FIDO_ERR_NO_CREDENTIALS = 0x2e;
constexpr int FIDO_ERR_PIN_INVALID = 0x31;
constexpr int FIDO_ERR_PIN_REQUIRED = 0x36;
constexpr int FIDO_ERR_UV_BLOCKED = 0x3c;
constexpr int FIDO_ERR_PIN_AUTH_BLOCKED = 0x34;
constexpr int FIDO_ERR_PIN_BLOCKED = 0x32;
constexpr int FIDO_ERR_OPERATION_DENIED = 0x27;
constexpr int FIDO_ERR_UNSUPPORTED_OPTION = 0x2b;
constexpr int FIDO_ERR_CREDENTIAL_EXCLUDED = 0x19;
constexpr int COSE_ES256 = -7;
constexpr int FIDO_OPT_OMIT = 0;
constexpr int FIDO_OPT_TRUE = 2;

struct Fido {
    void (*init)(int);
    void* (*dev_info_new)(size_t);
    int (*dev_info_manifest)(void*, size_t, size_t*);
    void const* (*dev_info_ptr)(void const*, size_t);
    char const* (*dev_info_path)(void const*);
    void (*dev_info_free)(void**, size_t);
    void* (*dev_new)();
    int (*dev_open)(void*, char const*);
    int (*dev_close)(void*);
    void (*dev_free)(void**);
    int (*dev_set_timeout)(void*, int);
    int (*dev_cancel)(void*);
    bool (*dev_has_pin)(void const*);
    // NB: Optional, as libfido2 before 1.7 lacks it. Without it, a key counts as one without a built-in verification.
    bool (*dev_has_uv)(void const*);
    void* (*assert_new)();
    void (*assert_free)(void**);
    int (*assert_set_rp)(void*, char const*);
    int (*assert_set_clientdata_hash)(void*, unsigned char const*, size_t);
    int (*assert_allow_cred)(void*, unsigned char const*, size_t);
    int (*assert_set_up)(void*, int);
    int (*assert_set_uv)(void*, int);
    int (*dev_get_assert)(void*, void*, char const*);
    size_t (*assert_count)(void const*);
    unsigned char const* (*assert_authdata_raw_ptr)(void const*, size_t);
    size_t (*assert_authdata_raw_len)(void const*, size_t);
    unsigned char const* (*assert_sig_ptr)(void const*, size_t);
    size_t (*assert_sig_len)(void const*, size_t);
    unsigned char const* (*assert_id_ptr)(void const*, size_t);
    size_t (*assert_id_len)(void const*, size_t);
    unsigned char const* (*assert_user_id_ptr)(void const*, size_t);
    size_t (*assert_user_id_len)(void const*, size_t);
    void* (*cred_new)();
    void (*cred_free)(void**);
    int (*cred_set_type)(void*, int);
    int (*cred_set_clientdata_hash)(void*, unsigned char const*, size_t);
    int (*cred_set_rp)(void*, char const*, char const*);
    int (*cred_set_user)(void*, unsigned char const*, size_t, char const*, char const*, char const*);
    int (*cred_set_uv)(void*, int);
    int (*cred_exclude)(void*, unsigned char const*, size_t);
    int (*dev_make_cred)(void*, void*, char const*);
    unsigned char const* (*cred_authdata_raw_ptr)(void const*);
    size_t (*cred_authdata_raw_len)(void const*);
    unsigned char const* (*cred_id_ptr)(void const*);
    size_t (*cred_id_len)(void const*);
    unsigned char const* (*cred_pubkey_ptr)(void const*);
    size_t (*cred_pubkey_len)(void const*);
};

Fido const* fido()
{
    static Optional<Fido> loaded;
    static bool tried = false;
    if (tried)
        return loaded.has_value() ? &*loaded : nullptr;
    tried = true;

    void* library = dlopen("libfido2.so.1", RTLD_NOW | RTLD_LOCAL);
    if (!library)
        return nullptr;
    Fido functions {};
    bool complete = true;
    auto load = [&](auto& function, char const* name) {
        function = reinterpret_cast<RemoveReference<decltype(function)>>(dlsym(library, name));
        if (!function)
            complete = false;
    };
    load(functions.init, "fido_init");
    load(functions.dev_info_new, "fido_dev_info_new");
    load(functions.dev_info_manifest, "fido_dev_info_manifest");
    load(functions.dev_info_ptr, "fido_dev_info_ptr");
    load(functions.dev_info_path, "fido_dev_info_path");
    load(functions.dev_info_free, "fido_dev_info_free");
    load(functions.dev_new, "fido_dev_new");
    load(functions.dev_open, "fido_dev_open");
    load(functions.dev_close, "fido_dev_close");
    load(functions.dev_free, "fido_dev_free");
    load(functions.dev_set_timeout, "fido_dev_set_timeout");
    load(functions.dev_cancel, "fido_dev_cancel");
    load(functions.dev_has_pin, "fido_dev_has_pin");
    load(functions.assert_new, "fido_assert_new");
    load(functions.assert_free, "fido_assert_free");
    load(functions.assert_set_rp, "fido_assert_set_rp");
    load(functions.assert_set_clientdata_hash, "fido_assert_set_clientdata_hash");
    load(functions.assert_allow_cred, "fido_assert_allow_cred");
    load(functions.assert_set_up, "fido_assert_set_up");
    load(functions.assert_set_uv, "fido_assert_set_uv");
    load(functions.dev_get_assert, "fido_dev_get_assert");
    load(functions.assert_count, "fido_assert_count");
    load(functions.assert_authdata_raw_ptr, "fido_assert_authdata_raw_ptr");
    load(functions.assert_authdata_raw_len, "fido_assert_authdata_raw_len");
    load(functions.assert_sig_ptr, "fido_assert_sig_ptr");
    load(functions.assert_sig_len, "fido_assert_sig_len");
    load(functions.assert_id_ptr, "fido_assert_id_ptr");
    load(functions.assert_id_len, "fido_assert_id_len");
    load(functions.assert_user_id_ptr, "fido_assert_user_id_ptr");
    load(functions.assert_user_id_len, "fido_assert_user_id_len");
    load(functions.cred_new, "fido_cred_new");
    load(functions.cred_free, "fido_cred_free");
    load(functions.cred_set_type, "fido_cred_set_type");
    load(functions.cred_set_clientdata_hash, "fido_cred_set_clientdata_hash");
    load(functions.cred_set_rp, "fido_cred_set_rp");
    load(functions.cred_set_user, "fido_cred_set_user");
    load(functions.cred_set_uv, "fido_cred_set_uv");
    load(functions.cred_exclude, "fido_cred_exclude");
    load(functions.dev_make_cred, "fido_dev_make_cred");
    load(functions.cred_authdata_raw_ptr, "fido_cred_authdata_raw_ptr");
    load(functions.cred_authdata_raw_len, "fido_cred_authdata_raw_len");
    load(functions.cred_id_ptr, "fido_cred_id_ptr");
    load(functions.cred_id_len, "fido_cred_id_len");
    load(functions.cred_pubkey_ptr, "fido_cred_pubkey_ptr");
    load(functions.cred_pubkey_len, "fido_cred_pubkey_len");
    functions.dev_has_uv = reinterpret_cast<bool (*)(void const*)>(dlsym(library, "fido_dev_has_uv"));
    if (!complete) {
        dlclose(library);
        return nullptr;
    }
    functions.init(0);
    loaded = functions;
    return &*loaded;
}

Error error_for(int status)
{
    switch (status) {
    case FIDO_ERR_NO_CREDENTIALS:
        return Error::NoCredential;
    case FIDO_ERR_CREDENTIAL_EXCLUDED:
        return Error::AlreadyRegistered;
    case FIDO_ERR_PIN_REQUIRED:
    case FIDO_ERR_UNSUPPORTED_OPTION:
        return Error::PinRequired;
    case FIDO_ERR_PIN_INVALID:
        return Error::PinInvalid;
    case FIDO_ERR_USER_PRESENCE_REQUIRED:
    case FIDO_ERR_ACTION_TIMEOUT:
    case FIDO_ERR_USER_ACTION_TIMEOUT:
    case FIDO_ERR_RX:
        return Error::TimedOut;
    case FIDO_ERR_KEEPALIVE_CANCEL:
        return Error::Cancelled;
    case FIDO_ERR_PIN_BLOCKED:
    case FIDO_ERR_PIN_AUTH_BLOCKED:
    case FIDO_ERR_UV_BLOCKED:
    case FIDO_ERR_OPERATION_DENIED:
        return Error::Failed;
    default:
        dbgln("SecurityKey: libfido2 answered {}", status);
        return Error::Failed;
    }
}

// The path of the first security key plugged in.
Optional<ByteString> first_device(Fido const& f)
{
    constexpr size_t max_devices = 16;
    auto* list = f.dev_info_new(max_devices);
    if (!list)
        return {};
    size_t count = 0;
    Optional<ByteString> path;
    if (f.dev_info_manifest(list, max_devices, &count) == FIDO_OK && count > 0) {
        if (auto const* info = f.dev_info_ptr(list, 0); info && f.dev_info_path(info))
            path = ByteString { f.dev_info_path(info) };
    }
    f.dev_info_free(&list, max_devices);
    return path;
}

// With a prompt that tells the user to plug in the key, the request waits up to a minute for one to appear.
Variant<ByteString, Error> wait_for_device(Fido const& f, Cancellation* cancellation)
{
    auto deadline = MonotonicTime::now() + AK::Duration::from_seconds(60);
    while (true) {
        if (cancellation && cancellation->is_cancelled())
            return Error::Cancelled;
        if (auto path = first_device(f); path.has_value())
            return path.release_value();
        if (!cancellation || MonotonicTime::now() >= deadline)
            return Error::NoDevice;
        (void)Core::System::sleep_ms(250);
    }
}

// https://w3c.github.io/webauthn/#sctn-authenticator-data
constexpr u8 FLAG_USER_PRESENT = 0x01;
constexpr u8 FLAG_USER_VERIFIED = 0x04;

u8 authenticator_data_flags(ReadonlyBytes authenticator_data)
{
    // NB: The flags follow the 32 bytes of the SHA-256 hash of the RP ID.
    return authenticator_data.size() > 32 ? authenticator_data[32] : 0;
}

// How the key is to verify the user, by CTAP 2.1 (https://fidoalliance.org/specs/fido-v2.1-ps-20210615/fido-client-to-authenticator-protocol-v2.1-ps-20210615.html#sctn-makeCred-platform-actions):
// a key with a built-in verification, such as a fingerprint, is asked with the "uv" option; a key that verifies only
// with its PIN gets the PIN, with which libfido2 asks for a pinUvAuthToken. A key without a built-in verification must
// never be sent the "uv" option alone: some keys refuse it, others answer without verifying the user, which a site that
// requires the verification then rejects.
// NB: With the PIN, the "uv" option is set as well, as libfido2's own tools do: libfido2 then verifies with the PIN
//     through a pinUvAuthToken, as Dumango did before.
enum class Verification {
    None,
    BuiltIn,
    Pin,
};

// NB: A key that can verify the user always does, whatever the site asks: one with a PIN always asks for it, so that
//     nobody who merely holds the key can sign in with it.
Variant<Verification, Error> verification_for(Fido const& f, void* device, bool required, bool has_pin_answer)
{
    if (has_pin_answer)
        return Verification::Pin;
    if (f.dev_has_uv && f.dev_has_uv(device))
        return Verification::BuiltIn;
    if (f.dev_has_pin(device))
        return Error::PinRequired;
    // A key that can verify no user cannot give what the site requires.
    if (required)
        return Error::VerificationUnavailable;
    return Verification::None;
}

AssertionResult assert_with(Fido const& f, void* device, AssertionRequest const& request, StringView rp)
{
    auto* assertion = f.assert_new();
    if (!assertion)
        return Error::Failed;
    ScopeGuard free_assertion = [&] { f.assert_free(&assertion); };

    auto rp_string = ByteString { rp };
    if (f.assert_set_rp(assertion, rp_string.characters()) != FIDO_OK
        || f.assert_set_clientdata_hash(assertion, request.client_data_hash.data(), request.client_data_hash.size()) != FIDO_OK
        || f.assert_set_up(assertion, FIDO_OPT_TRUE) != FIDO_OK)
        return Error::Failed;
    for (auto const& id : request.credential_ids) {
        if (f.assert_allow_cred(assertion, id.data(), id.size()) != FIDO_OK)
            return Error::Failed;
    }

    auto verification = verification_for(f, device, request.user_verification_required, request.pin.has_value());
    if (verification.has<Error>())
        return verification.get<Error>();
    if (f.assert_set_uv(assertion, verification.get<Verification>() != Verification::None ? FIDO_OPT_TRUE : FIDO_OPT_OMIT) != FIDO_OK)
        return Error::Failed;

    ByteString pin_string;
    if (request.pin.has_value())
        pin_string = request.pin->to_byte_string();
    auto status = f.dev_get_assert(device, assertion, request.pin.has_value() ? pin_string.characters() : nullptr);
    if (status != FIDO_OK) {
        dbgln("SecurityKey: the key gave no assertion for {} (libfido2 {})", rp, status);
        // A key with a built-in verification that failed, or was refused, can still verify with its PIN.
        if (verification.get<Verification>() == Verification::BuiltIn && f.dev_has_pin(device) && status != FIDO_ERR_NO_CREDENTIALS && status != FIDO_ERR_KEEPALIVE_CANCEL)
            return Error::PinRequired;
        return error_for(status);
    }
    if (f.assert_count(assertion) < 1)
        return Error::Failed;

    Assertion result;
    auto copy = [](unsigned char const* data, size_t length) {
        return MUST(ByteBuffer::copy(ReadonlyBytes { data, length }));
    };
    result.authenticator_data = copy(f.assert_authdata_raw_ptr(assertion, 0), f.assert_authdata_raw_len(assertion, 0));
    result.signature = copy(f.assert_sig_ptr(assertion, 0), f.assert_sig_len(assertion, 0));
    if (auto length = f.assert_id_len(assertion, 0); length > 0)
        result.credential_id = copy(f.assert_id_ptr(assertion, 0), length);
    else if (request.credential_ids.size() == 1)
        result.credential_id = request.credential_ids.first();
    if (auto length = f.assert_user_id_len(assertion, 0); length > 0)
        result.user_handle = copy(f.assert_user_id_ptr(assertion, 0), length);
    if (result.authenticator_data.is_empty() || result.signature.is_empty() || result.credential_id.is_empty())
        return Error::Failed;
    // https://w3c.github.io/webauthn/#sctn-getAssertion: the key must have checked the user's presence, and verified the
    // user when the site requires it. An answer without these would only fail at the site.
    auto flags = authenticator_data_flags(result.authenticator_data);
    if (!(flags & FLAG_USER_PRESENT))
        return Error::Failed;
    if (request.user_verification_required && !(flags & FLAG_USER_VERIFIED)) {
        dbgln("SecurityKey: the key answered for {} without verifying the user", rp);
        if (!request.pin.has_value() && f.dev_has_pin(device))
            return Error::PinRequired;
        return Error::VerificationUnavailable;
    }
    return result;
}

// A device opened for one request, closed and freed when it goes.
struct OpenDevice {
    AK_ALLOC_WITH_KMALLOC;

    Fido const* f { nullptr };
    void* device { nullptr };
    RefPtr<Cancellation> cancellation;
    ~OpenDevice()
    {
        if (cancellation)
            cancellation->detach_device();
        if (device) {
            f->dev_close(device);
            f->dev_free(&device);
        }
    }
};

static Variant<OwnPtr<OpenDevice>, Error> open_first_device(Cancellation* cancellation)
{
    auto const* f = fido();
    if (!f)
        return Error::Unavailable;
    auto path = wait_for_device(*f, cancellation);
    if (path.has<Error>())
        return path.get<Error>();
    auto* device = f->dev_new();
    if (!device)
        return Error::Failed;
    if (f->dev_open(device, path.get<ByteString>().characters()) != FIDO_OK) {
        f->dev_free(&device);
        return Error::NoDevice;
    }
    // The user has a minute to touch the key.
    f->dev_set_timeout(device, 60'000);
    OwnPtr<OpenDevice> open = make<OpenDevice>();
    open->f = f;
    open->device = device;
    if (cancellation) {
        open->cancellation = cancellation;
        cancellation->attach_device(device, f->dev_cancel);
    }
    return open;
}

CredentialResult run_make_credential(CredentialRequest const& request)
{
    auto opened = open_first_device(request.cancellation.ptr());
    if (opened.has<Error>())
        return opened.get<Error>();
    auto& open = *opened.get<OwnPtr<OpenDevice>>();
    auto const& f = *open.f;

    auto* credential = f.cred_new();
    if (!credential)
        return Error::Failed;
    ScopeGuard free_credential = [&] { f.cred_free(&credential); };

    auto rp_id = request.rp_id.to_byte_string();
    auto rp_name = request.rp_name.to_byte_string();
    auto user_name = request.user_name.to_byte_string();
    auto user_display_name = request.user_display_name.to_byte_string();
    if (f.cred_set_type(credential, COSE_ES256) != FIDO_OK
        || f.cred_set_clientdata_hash(credential, request.client_data_hash.data(), request.client_data_hash.size()) != FIDO_OK
        || f.cred_set_rp(credential, rp_id.characters(), rp_name.is_empty() ? nullptr : rp_name.characters()) != FIDO_OK
        || f.cred_set_user(credential, request.user_id.data(), request.user_id.size(), user_name.characters(), user_display_name.is_empty() ? nullptr : user_display_name.characters(), nullptr) != FIDO_OK)
        return Error::Failed;
    for (auto const& id : request.excluded_credential_ids) {
        if (f.cred_exclude(credential, id.data(), id.size()) != FIDO_OK)
            return Error::Failed;
    }

    auto verification = verification_for(f, open.device, request.user_verification_required, request.pin.has_value());
    if (verification.has<Error>())
        return verification.get<Error>();
    if (f.cred_set_uv(credential, verification.get<Verification>() != Verification::None ? FIDO_OPT_TRUE : FIDO_OPT_OMIT) != FIDO_OK)
        return Error::Failed;

    ByteString pin_string;
    if (request.pin.has_value())
        pin_string = request.pin->to_byte_string();
    auto status = f.dev_make_cred(open.device, credential, request.pin.has_value() ? pin_string.characters() : nullptr);
    if (status != FIDO_OK) {
        dbgln("SecurityKey: the key registered no credential for {} (libfido2 {})", request.rp_id, status);
        // NB: A key with a PIN often wants it to register a credential at all.
        if (!request.pin.has_value() && f.dev_has_pin(open.device) && status != FIDO_ERR_CREDENTIAL_EXCLUDED && status != FIDO_ERR_USER_PRESENCE_REQUIRED && status != FIDO_ERR_ACTION_TIMEOUT && status != FIDO_ERR_RX)
            return Error::PinRequired;
        return error_for(status);
    }

    auto copy = [](unsigned char const* data, size_t length) {
        return MUST(ByteBuffer::copy(ReadonlyBytes { data, length }));
    };
    Credential result;
    result.authenticator_data = copy(f.cred_authdata_raw_ptr(credential), f.cred_authdata_raw_len(credential));
    result.credential_id = copy(f.cred_id_ptr(credential), f.cred_id_len(credential));
    // NB: The public key of an ES256 credential is its point, x and then y.
    auto public_key = ReadonlyBytes { f.cred_pubkey_ptr(credential), f.cred_pubkey_len(credential) };
    if (result.authenticator_data.is_empty() || result.credential_id.is_empty() || public_key.size() != 64)
        return Error::Failed;
    result.public_key_x = copy(public_key.data(), 32);
    result.public_key_y = copy(public_key.data() + 32, 32);
    auto flags = authenticator_data_flags(result.authenticator_data);
    if (!(flags & FLAG_USER_PRESENT))
        return Error::Failed;
    if (request.user_verification_required && !(flags & FLAG_USER_VERIFIED)) {
        dbgln("SecurityKey: the key registered a credential for {} without verifying the user", request.rp_id);
        return Error::VerificationUnavailable;
    }
    return result;
}

AssertionResult run(AssertionRequest const& request)
{
    auto opened = open_first_device(request.cancellation.ptr());
    if (opened.has<Error>())
        return opened.get<Error>();
    auto& open = *opened.get<OwnPtr<OpenDevice>>();
    auto const* f = open.f;
    auto* device = open.device;

    auto result = assert_with(*f, device, request, request.rp_id);
    // A key registered with U2F knows the site by its AppID instead.
    if (result.has<Error>() && result.get<Error>() == Error::NoCredential && request.appid.has_value()) {
        result = assert_with(*f, device, request, *request.appid);
        if (result.has<Assertion>())
            result.get<Assertion>().appid_used = true;
    }
    return result;
}

}

bool is_available()
{
    return fido() != nullptr;
}

bool needs_browser_prompt()
{
    return true;
}

void make_credential(CredentialRequest request, Function<void(CredentialResult)> callback)
{
    Threading::ThreadPool::the().submit([request = move(request), callback = move(callback), event_loop = Core::EventLoop::current_weak()] mutable {
        CredentialResult result = run_make_credential(request);
        if (request.cancellation && request.cancellation->is_cancelled())
            result = Error::Cancelled;
        auto origin_event_loop = event_loop->take();
        if (!origin_event_loop.is_alive())
            return;
        origin_event_loop->deferred_invoke([callback = move(callback), result = move(result)] mutable {
            callback(move(result));
        });
    });
}

void get_assertion(AssertionRequest request, Function<void(AssertionResult)> callback)
{
    Threading::ThreadPool::the().submit([request = move(request), callback = move(callback), event_loop = Core::EventLoop::current_weak()] mutable {
        AssertionResult result = run(request);
        if (request.cancellation && request.cancellation->is_cancelled())
            result = Error::Cancelled;
        auto origin_event_loop = event_loop->take();
        if (!origin_event_loop.is_alive())
            return;
        origin_event_loop->deferred_invoke([callback = move(callback), result = move(result)] mutable {
            callback(move(result));
        });
    });
}

#elif defined(AK_OS_WINDOWS)

// https://learn.microsoft.com/en-us/windows/win32/api/webauthn/
// NB: Windows's own WebAuthn talks to security keys, shows its dialog for the touch and the PIN, and needs a window to
//     place that dialog over, which is the one in front, the browser's.
namespace {

Vector<wchar_t> wide(StringView text)
{
    Vector<wchar_t> result;
    auto length = MultiByteToWideChar(CP_UTF8, 0, text.characters_without_null_termination(), static_cast<int>(text.length()), nullptr, 0);
    result.resize(length + 1);
    if (length > 0)
        MultiByteToWideChar(CP_UTF8, 0, text.characters_without_null_termination(), static_cast<int>(text.length()), result.data(), length);
    result[length] = 0;
    return result;
}

// https://w3c.github.io/webauthn/#enumdef-userverificationrequirement
DWORD user_verification_requirement(bool required, bool preferred)
{
    // NB: Never "discouraged": a key with a PIN is always asked for it, as on Linux.
    (void)preferred;
    if (required)
        return WEBAUTHN_USER_VERIFICATION_REQUIREMENT_REQUIRED;
    return WEBAUTHN_USER_VERIFICATION_REQUIREMENT_PREFERRED;
}

Error error_for(HRESULT result)
{
    if (result == NTE_EXISTS)
        return Error::AlreadyRegistered;
    if (result == NTE_NOT_FOUND)
        return Error::NoCredential;
    if (result == NTE_USER_CANCELLED || result == HRESULT_FROM_WIN32(ERROR_CANCELLED))
        return Error::TimedOut;
    return Error::Failed;
}

Vector<WEBAUTHN_CREDENTIAL> credential_list(Vector<ByteBuffer> const& ids)
{
    Vector<WEBAUTHN_CREDENTIAL> credentials;
    for (auto const& id : ids) {
        WEBAUTHN_CREDENTIAL credential {};
        credential.dwVersion = WEBAUTHN_CREDENTIAL_CURRENT_VERSION;
        credential.cbId = static_cast<DWORD>(id.size());
        credential.pbId = const_cast<BYTE*>(id.data());
        credential.pwszCredentialType = WEBAUTHN_CREDENTIAL_TYPE_PUBLIC_KEY;
        credentials.append(credential);
    }
    return credentials;
}

WEBAUTHN_CLIENT_DATA client_data(ByteBuffer const& json)
{
    WEBAUTHN_CLIENT_DATA data {};
    data.dwVersion = WEBAUTHN_CLIENT_DATA_CURRENT_VERSION;
    data.cbClientDataJSON = static_cast<DWORD>(json.size());
    data.pbClientDataJSON = const_cast<BYTE*>(json.data());
    data.pwszHashAlgId = WEBAUTHN_HASH_ALGORITHM_SHA_256;
    return data;
}

ByteBuffer copy(BYTE const* data, DWORD length)
{
    return MUST(ByteBuffer::copy(ReadonlyBytes { data, length }));
}

// The x and y of the credential's P-256 public key, from the COSE key at the end of its attested credential data.
Optional<Credential> credential_from_authenticator_data(ReadonlyBytes data)
{
    // rpIdHash (32), flags (1), signCount (4), AAGUID (16), credentialIdLength (2), credentialId, credentialPublicKey.
    if (data.size() < 55)
        return {};
    size_t id_length = (data[53] << 8) | data[54];
    if (data.size() < 55 + id_length)
        return {};
    Credential credential;
    credential.credential_id = MUST(ByteBuffer::copy(data.slice(55, id_length)));
    auto key = data.slice(55 + id_length);
    // NB: An ES256 COSE key holds -2 (x) and -3 (y) as 32-byte strings: 0x21 0x58 0x20 and 0x22 0x58 0x20 lead them.
    auto find = [&](u8 label) -> Optional<ByteBuffer> {
        for (size_t i = 0; i + 35 <= key.size(); ++i) {
            if (key[i] == label && key[i + 1] == 0x58 && key[i + 2] == 0x20)
                return MUST(ByteBuffer::copy(key.slice(i + 3, 32)));
        }
        return {};
    };
    auto x = find(0x21);
    auto y = find(0x22);
    if (!x.has_value() || !y.has_value())
        return {};
    credential.public_key_x = x.release_value();
    credential.public_key_y = y.release_value();
    return credential;
}

AssertionResult run(AssertionRequest const& request)
{
    auto rp_id = wide(request.rp_id);
    auto credentials = credential_list(request.credential_ids);
    auto data = client_data(request.client_data_json);

    WEBAUTHN_AUTHENTICATOR_GET_ASSERTION_OPTIONS options {};
    options.dwVersion = WEBAUTHN_AUTHENTICATOR_GET_ASSERTION_OPTIONS_CURRENT_VERSION;
    options.dwTimeoutMilliseconds = 60'000;
    options.CredentialList.cCredentials = static_cast<DWORD>(credentials.size());
    options.CredentialList.pCredentials = credentials.data();
    options.dwAuthenticatorAttachment = WEBAUTHN_AUTHENTICATOR_ATTACHMENT_CROSS_PLATFORM;
    options.dwUserVerificationRequirement = user_verification_requirement(request.user_verification_required, request.user_verification_preferred);
    Vector<wchar_t> appid;
    BOOL appid_used = FALSE;
    if (request.appid.has_value()) {
        appid = wide(*request.appid);
        options.pwszU2fAppId = appid.data();
        options.pbU2fAppId = &appid_used;
    }

    PWEBAUTHN_ASSERTION assertion = nullptr;
    auto result = WebAuthNAuthenticatorGetAssertion(GetForegroundWindow(), rp_id.data(), &data, &options, &assertion);
    if (FAILED(result) || !assertion)
        return error_for(result);
    ScopeGuard free_assertion = [&] { WebAuthNFreeAssertion(assertion); };

    Assertion answer;
    answer.authenticator_data = copy(assertion->pbAuthenticatorData, assertion->cbAuthenticatorData);
    answer.signature = copy(assertion->pbSignature, assertion->cbSignature);
    answer.credential_id = copy(assertion->Credential.pbId, assertion->Credential.cbId);
    if (assertion->cbUserId > 0)
        answer.user_handle = copy(assertion->pbUserId, assertion->cbUserId);
    answer.appid_used = appid_used == TRUE;
    if (answer.authenticator_data.is_empty() || answer.signature.is_empty() || answer.credential_id.is_empty())
        return Error::Failed;
    // NB: The authenticator data holds its flags after the 32 bytes of the RP ID hash: 0x04 is the user verified.
    if (request.user_verification_required && (answer.authenticator_data.size() <= 32 || !(answer.authenticator_data[32] & 0x04)))
        return Error::VerificationUnavailable;
    return answer;
}

CredentialResult run_make_credential(CredentialRequest const& request)
{
    auto rp_id = wide(request.rp_id);
    auto rp_name = wide(request.rp_name.is_empty() ? request.rp_id : request.rp_name);
    auto user_name = wide(request.user_name);
    auto user_display_name = wide(request.user_display_name.is_empty() ? request.user_name : request.user_display_name);

    WEBAUTHN_RP_ENTITY_INFORMATION rp {};
    rp.dwVersion = WEBAUTHN_RP_ENTITY_INFORMATION_CURRENT_VERSION;
    rp.pwszId = rp_id.data();
    rp.pwszName = rp_name.data();

    WEBAUTHN_USER_ENTITY_INFORMATION user {};
    user.dwVersion = WEBAUTHN_USER_ENTITY_INFORMATION_CURRENT_VERSION;
    user.cbId = static_cast<DWORD>(request.user_id.size());
    user.pbId = const_cast<BYTE*>(request.user_id.data());
    user.pwszName = user_name.data();
    user.pwszDisplayName = user_display_name.data();

    WEBAUTHN_COSE_CREDENTIAL_PARAMETER es256 {};
    es256.dwVersion = WEBAUTHN_COSE_CREDENTIAL_PARAMETER_CURRENT_VERSION;
    es256.pwszCredentialType = WEBAUTHN_CREDENTIAL_TYPE_PUBLIC_KEY;
    es256.lAlg = WEBAUTHN_COSE_ALGORITHM_ECDSA_P256_WITH_SHA256;
    WEBAUTHN_COSE_CREDENTIAL_PARAMETERS parameters {};
    parameters.cCredentialParameters = 1;
    parameters.pCredentialParameters = &es256;

    auto data = client_data(request.client_data_json);
    auto excluded = credential_list(request.excluded_credential_ids);
    WEBAUTHN_AUTHENTICATOR_MAKE_CREDENTIAL_OPTIONS options {};
    options.dwVersion = WEBAUTHN_AUTHENTICATOR_MAKE_CREDENTIAL_OPTIONS_CURRENT_VERSION;
    options.dwTimeoutMilliseconds = 60'000;
    options.CredentialList.cCredentials = static_cast<DWORD>(excluded.size());
    options.CredentialList.pCredentials = excluded.data();
    options.dwAuthenticatorAttachment = WEBAUTHN_AUTHENTICATOR_ATTACHMENT_CROSS_PLATFORM;
    options.dwUserVerificationRequirement = user_verification_requirement(request.user_verification_required, request.user_verification_preferred);
    options.dwAttestationConveyancePreference = WEBAUTHN_ATTESTATION_CONVEYANCE_PREFERENCE_NONE;

    PWEBAUTHN_CREDENTIAL_ATTESTATION attestation = nullptr;
    auto result = WebAuthNAuthenticatorMakeCredential(GetForegroundWindow(), &rp, &user, &parameters, &data, &options, &attestation);
    if (FAILED(result) || !attestation)
        return error_for(result);
    ScopeGuard free_attestation = [&] { WebAuthNFreeCredentialAttestation(attestation); };

    auto authenticator_data = copy(attestation->pbAuthenticatorData, attestation->cbAuthenticatorData);
    auto credential = credential_from_authenticator_data(authenticator_data);
    if (!credential.has_value())
        return Error::Failed;
    credential->authenticator_data = move(authenticator_data);
    return credential.release_value();
}

template<typename Result, typename Request>
void run_on_worker(Request request, Result (*run_request)(Request const&), Function<void(Result)> callback)
{
    Threading::ThreadPool::the().submit([request = move(request), run_request, callback = move(callback), event_loop = Core::EventLoop::current_weak()] mutable {
        auto result = run_request(request);
        auto origin_event_loop = event_loop->take();
        if (!origin_event_loop.is_alive())
            return;
        origin_event_loop->deferred_invoke([callback = move(callback), result = move(result)] mutable {
            callback(move(result));
        });
    });
}

}

bool is_available()
{
    return WebAuthNGetApiVersionNumber() >= 1;
}

bool needs_browser_prompt()
{
    return false;
}

void get_assertion(AssertionRequest request, Function<void(AssertionResult)> callback)
{
    run_on_worker<AssertionResult, AssertionRequest>(move(request), run, move(callback));
}

void make_credential(CredentialRequest request, Function<void(CredentialResult)> callback)
{
    run_on_worker<CredentialResult, CredentialRequest>(move(request), run_make_credential, move(callback));
}

#else

bool is_available()
{
    return false;
}

bool needs_browser_prompt()
{
    return false;
}

void get_assertion(AssertionRequest, Function<void(AssertionResult)> callback)
{
    callback(Error::Unavailable);
}

void make_credential(CredentialRequest, Function<void(CredentialResult)> callback)
{
    callback(Error::Unavailable);
}

#endif

}
