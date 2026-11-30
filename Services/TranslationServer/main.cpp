/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Translates on this device with Bergamot, for the browser's UI, which starts it and talks to it over its standard input
// and output. It reads nothing but the models below the directory it is given, and opens no connections.
//
// A request is the length of the rest in four bytes, then the request's ID in eight, then three strings, each its
// length in four bytes and its bytes: the model directory, the one of a second model to translate through English with,
// or nothing, and the HTML to translate. The answer is the length of the rest, the ID, a byte that says whether it
// worked, and the translated HTML as a string. All numbers are little-endian.

#include "translator/parser.h"
#include "translator/response.h"
#include "translator/response_options.h"
#include "translator/service.h"
#include "translator/translation_model.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/landlock.h>
#include <linux/seccomp.h>
#include <cerrno>
#include <cstddef>
#include <map>
#include <memory>
#include <string>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace {

using namespace marian::bergamot;

constexpr uint32_t maximum_request_size = 4 * 1024 * 1024;

bool read_exactly(void* buffer, size_t size)
{
    auto* bytes = static_cast<char*>(buffer);
    while (size > 0) {
        auto count = read(STDIN_FILENO, bytes, size);
        if (count <= 0)
            return false;
        bytes += count;
        size -= static_cast<size_t>(count);
    }
    return true;
}

bool write_exactly(void const* buffer, size_t size)
{
    auto const* bytes = static_cast<char const*>(buffer);
    while (size > 0) {
        auto count = write(STDOUT_FILENO, bytes, size);
        if (count <= 0)
            return false;
        bytes += count;
        size -= static_cast<size_t>(count);
    }
    return true;
}

class Reader {
public:
    explicit Reader(std::string const& data)
        : m_data(data)
    {
    }

    bool take(void* out, size_t size)
    {
        if (m_data.size() - m_position < size)
            return false;
        std::memcpy(out, m_data.data() + m_position, size);
        m_position += size;
        return true;
    }

    bool take_string(std::string& out)
    {
        uint32_t length = 0;
        if (!take(&length, sizeof(length)) || m_data.size() - m_position < length)
            return false;
        out.assign(m_data.data() + m_position, length);
        m_position += length;
        return true;
    }

private:
    std::string const& m_data;
    size_t m_position { 0 };
};

// The models must lie below the models directory, under names the browser gives them, so a request names a model by
// its directory and nothing else.
bool is_model_directory_name(std::string const& name)
{
    if (name.empty() || name.size() > 64)
        return false;
    for (auto c : name) {
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-'))
            return false;
    }
    return true;
}

std::string model_configuration(std::string const& directory)
{
    return "models:\n  - " + directory + "/model.bin\n"
        + "vocabs:\n  - " + directory + "/vocab.spm\n  - " + directory + "/vocab.spm\n"
        + "shortlist:\n  - " + directory + "/lex.bin\n  - false\n"
        + "beam-size: 1\nnormalize: 1.0\nword-penalty: 0\nmax-length-break: 128\nmini-batch-words: 1024\n"
        + "workspace: 128\nmax-length-factor: 2.0\nskip-cost: true\ncpu-threads: 0\nquiet: true\n"
        + "quiet-translation: true\ngemm-precision: int8shiftAlphaAll\nalignment: soft\n";
}

// Only the models can be read from here on, and nothing written or executed, as far as the kernel's Landlock reaches.
// Without Landlock, the helper does not run at all.
bool restrict_to_models(std::string const& models_directory)
{
    if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0)
        return false;

    landlock_ruleset_attr attributes {};
    attributes.handled_access_fs = LANDLOCK_ACCESS_FS_EXECUTE | LANDLOCK_ACCESS_FS_WRITE_FILE | LANDLOCK_ACCESS_FS_READ_FILE
        | LANDLOCK_ACCESS_FS_READ_DIR | LANDLOCK_ACCESS_FS_REMOVE_DIR | LANDLOCK_ACCESS_FS_REMOVE_FILE
        | LANDLOCK_ACCESS_FS_MAKE_CHAR | LANDLOCK_ACCESS_FS_MAKE_DIR | LANDLOCK_ACCESS_FS_MAKE_REG
        | LANDLOCK_ACCESS_FS_MAKE_SOCK | LANDLOCK_ACCESS_FS_MAKE_FIFO | LANDLOCK_ACCESS_FS_MAKE_BLOCK
        | LANDLOCK_ACCESS_FS_MAKE_SYM;
    // NB: Landlock from its fourth version on also stops TCP connections, which the system call filter below stops
    //     anyway, as it refuses every socket.
    auto abi = static_cast<int>(syscall(SYS_landlock_create_ruleset, nullptr, 0, LANDLOCK_CREATE_RULESET_VERSION));
    auto attributes_size = sizeof(attributes);
    if (abi >= 4)
        attributes.handled_access_net = LANDLOCK_ACCESS_NET_BIND_TCP | LANDLOCK_ACCESS_NET_CONNECT_TCP;
    else
        attributes_size = offsetof(landlock_ruleset_attr, handled_access_net);
    auto ruleset = static_cast<int>(syscall(SYS_landlock_create_ruleset, &attributes, attributes_size, 0));
    if (ruleset < 0)
        return false;

    // NB: The matrix code reads what the CPU is like when it first multiplies, which is after the models load.
    for (auto const* path : { models_directory.c_str(), "/proc/cpuinfo", "/sys/devices/system/cpu" }) {
        auto descriptor = open(path, O_PATH | O_CLOEXEC);
        if (descriptor < 0)
            continue;
        landlock_path_beneath_attr rule {};
        rule.allowed_access = LANDLOCK_ACCESS_FS_READ_FILE;
        if (std::strcmp(path, "/proc/cpuinfo") != 0)
            rule.allowed_access |= LANDLOCK_ACCESS_FS_READ_DIR;
        rule.parent_fd = descriptor;
        syscall(SYS_landlock_add_rule, ruleset, LANDLOCK_RULE_PATH_BENEATH, &rule, 0);
        close(descriptor);
    }
    auto restricted = syscall(SYS_landlock_restrict_self, ruleset, 0) == 0;
    close(ruleset);
    return restricted;
}

// The helper talks over the pipes it was given and nothing else: it gets no socket, starts no program and looks into
// no other process.
bool forbid_network_and_programs()
{
#if defined(__x86_64__)
#    define DENY(name) BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_##name, 0, 1), BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | EPERM)
    sock_filter filter[] = {
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(seccomp_data, arch)),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, AUDIT_ARCH_X86_64, 1, 0),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, offsetof(seccomp_data, nr)),
        // NB: The system calls of the x32 ABI share the architecture, and none of them is needed.
        BPF_JUMP(BPF_JMP | BPF_JGE | BPF_K, 0x40000000, 0, 1),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_KILL_PROCESS),
        DENY(socket),
        DENY(socketpair),
        DENY(connect),
        DENY(bind),
        DENY(listen),
        DENY(accept),
        DENY(accept4),
        DENY(execve),
        DENY(execveat),
        DENY(fork),
        DENY(vfork),
        DENY(ptrace),
        DENY(process_vm_readv),
        DENY(process_vm_writev),
        DENY(io_uring_setup),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW),
    };
#    undef DENY
    sock_fprog program { static_cast<unsigned short>(sizeof(filter) / sizeof(filter[0])), filter };
    return prctl(PR_SET_SECCOMP, SECCOMP_MODE_FILTER, &program) == 0;
#else
    return false;
#endif
}

}

int main(int argc, char** argv)
{
    if (argc != 2)
        return 1;
    std::string models_directory = argv[1];

    // NB: The service looks at the CPU when it starts, which it can no longer once restricted.
    BlockingService::Config config;
    config.cacheSize = 2000;
    config.logger.level = "off";
    BlockingService service(config);
    if (!restrict_to_models(models_directory) || !forbid_network_and_programs())
        return 1;
    std::map<std::string, std::shared_ptr<TranslationModel>> models;

    auto model_for = [&](std::string const& name) -> std::shared_ptr<TranslationModel> {
        if (!is_model_directory_name(name))
            return nullptr;
        if (auto it = models.find(name); it != models.end())
            return it->second;
        // NB: Marian ends the process on a missing file, so a model that is not all there is not loaded at all.
        for (auto const* file : { "/model.bin", "/vocab.spm", "/lex.bin" }) {
            if (access((models_directory + "/" + name + file).c_str(), R_OK) != 0)
                return nullptr;
        }
        try {
            auto model = std::make_shared<TranslationModel>(model_configuration(models_directory + "/" + name), MemoryBundle {}, 1);
            models[name] = model;
            return model;
        } catch (...) {
            return nullptr;
        }
    };

    while (true) {
        uint32_t size = 0;
        if (!read_exactly(&size, sizeof(size)) || size > maximum_request_size)
            return 0;
        std::string request(size, '\0');
        if (!read_exactly(request.data(), size))
            return 0;

        Reader reader(request);
        uint64_t id = 0;
        std::string first_model;
        std::string second_model;
        std::string html;
        bool parsed = reader.take(&id, sizeof(id)) && reader.take_string(first_model) && reader.take_string(second_model) && reader.take_string(html);

        std::string translated;
        bool ok = false;
        if (parsed) {
            try {
                auto first = model_for(first_model);
                auto second = second_model.empty() ? nullptr : model_for(second_model);
                if (first && (second_model.empty() || second)) {
                    ResponseOptions options;
                    options.HTML = true;
                    std::vector<std::string> sources { std::move(html) };
                    std::vector<ResponseOptions> response_options { options };
                    auto responses = second ? service.pivotMultiple(first, second, std::move(sources), response_options)
                                            : service.translateMultiple(first, std::move(sources), response_options);
                    if (responses.size() == 1) {
                        translated = std::move(responses.front().target.text);
                        ok = true;
                    }
                }
            } catch (...) {
                ok = false;
            }
        }

        uint32_t answer_size = static_cast<uint32_t>(sizeof(id) + 1 + sizeof(uint32_t) + translated.size());
        uint8_t status = ok ? 1 : 0;
        auto translated_size = static_cast<uint32_t>(translated.size());
        if (!write_exactly(&answer_size, sizeof(answer_size)) || !write_exactly(&id, sizeof(id)) || !write_exactly(&status, 1)
            || !write_exactly(&translated_size, sizeof(translated_size)) || !write_exactly(translated.data(), translated.size()))
            return 0;
    }
}
