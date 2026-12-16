/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/StringView.h>
#include <AK/Utf16String.h>
#include <LibJS/Runtime/GlobalObject.h>
#include <LibJS/Runtime/VM.h>
#include <LibJS/Script.h>
#include <stdlib.h>

// Type confusion in the optimizing JIT is the most common class of renderer bug the browsers patch. With the default
// thresholds, functions of a fuzzer input rarely run often enough to be compiled, so this target profiles every
// function from its first call, compiles it after about two more, and exits compiled code at random checks so that
// deoptimization runs too. "sync" and a fixed seed make every run of an input the same. LIBJS_JIT overrides this.
extern "C" int LLVMFuzzerInitialize(int*, char***)
{
    setenv("LIBJS_JIT", "on,warmup=0,threshold=2,sync,seed=1,stress-exits=20,stress-invalidate=10", 0);
    return 0;
}

extern "C" int LLVMFuzzerTestOneInput(uint8_t const* data, size_t size)
{
    AK::set_debug_enabled(false);
    auto js = StringView(static_cast<unsigned char const*>(data), size);
    if (!Utf8View(js).validate())
        return 0;
    auto source_text = Utf16String::from_utf8_without_validation(js);
    auto vm = JS::VM::create();
    auto root_execution_context = JS::create_simple_execution_context<JS::GlobalObject>(*vm);
    auto& realm = *root_execution_context->realm();
    auto parse_result = JS::Script::parse(source_text.utf16_view(), realm);
    if (!parse_result.is_error())
        (void)vm->run(parse_result.value());

    return 0;
}
