/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Variant.h>
#include <LibCore/EventLoop.h>
#include <LibThreading/ThreadPool.h>
#include <LibWebView/SecurityKey.h>

#if defined(AK_OS_LINUX) || defined(AK_OS_BSD_GENERIC)
#    include <dlfcn.h>
#    define HAS_LIBFIDO2 1
#endif

namespace WebView::SecurityKey {

#if defined(HAS_LIBFIDO2)

// NB: libfido2 is loaded when it is first needed, so that the browser neither needs its headers to build nor the
//     library to run. These are the few functions of its stable C interface that an assertion takes.
namespace {

constexpr int FIDO_OK = 0;
constexpr int FIDO_ERR_RX = -2;
constexpr int FIDO_ERR_USER_PRESENCE_REQUIRED = -8;
constexpr int FIDO_ERR_ACTION_TIMEOUT = 0x2f;
constexpr int FIDO_ERR_NO_CREDENTIALS = 0x2e;
constexpr int FIDO_ERR_PIN_INVALID = 0x31;
constexpr int FIDO_ERR_PIN_REQUIRED = 0x36;
constexpr int FIDO_ERR_UV_BLOCKED = 0x3c;
constexpr int FIDO_ERR_PIN_AUTH_BLOCKED = 0x34;
constexpr int FIDO_ERR_PIN_BLOCKED = 0x32;
constexpr int FIDO_ERR_OPERATION_DENIED = 0x27;
constexpr int FIDO_ERR_UNSUPPORTED_OPTION = 0x2b;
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
    bool (*dev_has_pin)(void const*);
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
    case FIDO_ERR_PIN_REQUIRED:
    case FIDO_ERR_UNSUPPORTED_OPTION:
        return Error::PinRequired;
    case FIDO_ERR_PIN_INVALID:
        return Error::PinInvalid;
    case FIDO_ERR_USER_PRESENCE_REQUIRED:
    case FIDO_ERR_ACTION_TIMEOUT:
    case FIDO_ERR_RX:
        return Error::TimedOut;
    case FIDO_ERR_PIN_BLOCKED:
    case FIDO_ERR_PIN_AUTH_BLOCKED:
    case FIDO_ERR_UV_BLOCKED:
    case FIDO_ERR_OPERATION_DENIED:
    default:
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

AssertionResult assert_with(Fido const& f, void* device, AssertionRequest const& request, StringView rp)
{
    auto* assertion = f.assert_new();
    if (!assertion)
        return Error::Failed;
    ScopeGuard free_assertion = [&] { f.assert_free(&assertion); };

    auto rp_string = ByteString { rp };
    if (f.assert_set_rp(assertion, rp_string.characters()) != FIDO_OK
        || f.assert_set_clientdata_hash(assertion, request.client_data_hash.data(), request.client_data_hash.size()) != FIDO_OK
        || f.assert_set_up(assertion, FIDO_OPT_TRUE) != FIDO_OK
        || f.assert_set_uv(assertion, request.user_verification_required ? FIDO_OPT_TRUE : FIDO_OPT_OMIT) != FIDO_OK)
        return Error::Failed;
    for (auto const& id : request.credential_ids) {
        if (f.assert_allow_cred(assertion, id.data(), id.size()) != FIDO_OK)
            return Error::Failed;
    }

    ByteString pin_string;
    if (request.pin.has_value())
        pin_string = request.pin->to_byte_string();
    // A key with a PIN needs it only when the site asks for the user to be verified.
    auto status = f.dev_get_assert(device, assertion, request.pin.has_value() ? pin_string.characters() : nullptr);
    if (status != FIDO_OK) {
        if (request.user_verification_required && !request.pin.has_value() && f.dev_has_pin(device) && status != FIDO_ERR_NO_CREDENTIALS)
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
    return result;
}

AssertionResult run(AssertionRequest const& request)
{
    auto const* f = fido();
    if (!f)
        return Error::Unavailable;
    auto path = first_device(*f);
    if (!path.has_value())
        return Error::NoDevice;

    auto* device = f->dev_new();
    if (!device)
        return Error::Failed;
    ScopeGuard free_device = [&] { f->dev_free(&device); };
    if (f->dev_open(device, path->characters()) != FIDO_OK)
        return Error::NoDevice;
    ScopeGuard close_device = [&] { f->dev_close(device); };
    // The user has a minute to touch the key.
    f->dev_set_timeout(device, 60'000);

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

void get_assertion(AssertionRequest request, Function<void(AssertionResult)> callback)
{
    Threading::ThreadPool::the().submit([request = move(request), callback = move(callback), event_loop = Core::EventLoop::current_weak()] mutable {
        auto result = run(request);
        auto origin_event_loop = event_loop->take();
        if (!origin_event_loop.is_alive())
            return;
        origin_event_loop->deferred_invoke([callback = move(callback), result = move(result)] mutable {
            callback(move(result));
        });
    });
}

#else

bool is_available()
{
    return false;
}

void get_assertion(AssertionRequest, Function<void(AssertionResult)> callback)
{
    callback(Error::Unavailable);
}

#endif

}
