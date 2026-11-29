/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/ByteString.h>
#include <AK/Function.h>
#include <LibTest/TestCase.h>
#include <Services/RendererSandbox.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdlib.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

// These tests apply the real sandbox of the renderer in a child process, then try what a renderer taken over by a page
// must not be able to do: read or change the user's files, reach the network or another program, or start a program.
// Each operation exits with 0 when it succeeded, so a test expects anything else.

static bool sandboxed_operation_succeeds(Function<bool()> const& operation)
{
    auto child = fork();
    VERIFY(child >= 0);
    if (child == 0) {
        rlimit limit { 0, 0 };
        setrlimit(RLIMIT_CORE, &limit);
        if (RendererSandbox::apply_sandbox({}).is_error())
            _exit(2);
        _exit(operation() ? 0 : 1);
    }

    int status = 0;
    VERIFY(waitpid(child, &status, 0) == child);
    // NB: A sandbox that could not be applied would make every test pass, so that fails them all.
    VERIFY(!WIFEXITED(status) || WEXITSTATUS(status) != 2);
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

// A file outside the renderer's paths, which stands in for the user's files and the browser profile.
struct UserFile {
    UserFile()
    {
        char path_template[] = "/tmp/TestRendererSandbox.XXXXXX";
        auto fd = mkstemp(path_template);
        VERIFY(fd >= 0);
        VERIFY(write(fd, "geheim", 6) == 6);
        close(fd);
        path = path_template;
    }

    ~UserFile() { unlink(path.characters()); }

    ByteString path;
};

TEST_CASE(renderer_cannot_read_the_users_files)
{
    UserFile file;
    EXPECT(!sandboxed_operation_succeeds([&] {
        auto fd = open(file.path.characters(), O_RDONLY | O_CLOEXEC);
        return fd >= 0;
    }));
}

TEST_CASE(renderer_cannot_change_the_users_files)
{
    UserFile file;
    EXPECT(!sandboxed_operation_succeeds([&] {
        auto fd = open(file.path.characters(), O_WRONLY | O_TRUNC | O_CLOEXEC);
        return fd >= 0;
    }));
    EXPECT(!sandboxed_operation_succeeds([&] {
        return unlink(file.path.characters()) == 0;
    }));
}

TEST_CASE(renderer_cannot_read_the_home_directory)
{
    auto const* home = getenv("HOME");
    VERIFY(home);
    EXPECT(!sandboxed_operation_succeeds([&] {
        auto fd = open(home, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        return fd >= 0;
    }));
}

TEST_CASE(renderer_cannot_reach_the_network)
{
    EXPECT(!sandboxed_operation_succeeds([] {
        auto fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
        return fd >= 0;
    }));
    EXPECT(!sandboxed_operation_succeeds([] {
        auto fd = socket(AF_INET6, SOCK_DGRAM | SOCK_CLOEXEC, 0);
        return fd >= 0;
    }));
}

TEST_CASE(renderer_cannot_connect_to_other_programs)
{
    EXPECT(!sandboxed_operation_succeeds([] {
        auto fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        return fd >= 0;
    }));
}

TEST_CASE(renderer_cannot_start_programs)
{
    EXPECT(!sandboxed_operation_succeeds([] {
        char const* arguments[] = { "/bin/true", nullptr };
        execv("/bin/true", const_cast<char* const*>(arguments));
        return false;
    }));
    // NB: execv returns only when it failed; a program that started would exit with 0 itself.
}
