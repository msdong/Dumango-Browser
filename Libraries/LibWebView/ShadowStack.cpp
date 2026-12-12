/*
 * Copyright (c) 2026, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibCore/Environment.h>
#include <LibWebView/ShadowStack.h>

namespace WebView {

Optional<ByteString> shadow_stack_environment_entry()
{
#if defined(AK_OS_LINUX) && defined(__x86_64__) && defined(__CET__)
    // A hardware shadow stack keeps a second copy of every return address that ordinary code cannot write, so a
    // memory-safety bug that overwrites a return address on the stack crashes the process instead of taking over its
    // control flow. glibc only switches it on when asked to. "permissive" turns it off again, instead of refusing to
    // load, if the process loads a system library that is not built for it, such as some GPU drivers.
    // LADYBIRD_SHADOW_STACK=off leaves it off, to rule it out when looking into a crash.
    if (Core::Environment::get("LADYBIRD_SHADOW_STACK"sv) == "off"sv)
        return {};
    return "GLIBC_TUNABLES=glibc.cpu.hwcaps=SHSTK:glibc.cpu.x86_shstk=permissive"sv;
#else
    return {};
#endif
}

}
