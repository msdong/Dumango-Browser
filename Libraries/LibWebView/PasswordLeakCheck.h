/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Function.h>
#include <AK/HashMap.h>
#include <AK/Optional.h>
#include <AK/String.h>
#include <AK/Time.h>
#include <AK/Vector.h>
#include <LibWebView/Export.h>

namespace WebView {

// Checks saved passwords against the passwords known from data breaches, with the k-anonymity range API of Have I Been
// Pwned (api.pwnedpasswords.com). Only the first five characters of each password's SHA-1 hash leave the device, and
// the answer lists hundreds of hashes that start with them, padded with made-up ones, so the service never learns a
// password or whether it was found. The user turns it on; nothing is checked before.
class WEBVIEW_API PasswordLeakCheck {
public:
    // The SHA-1 hash of a password in upper-case hexadecimal, as the service writes it.
    static String hash_of(StringView password);
    // How often the hash with this suffix (the 35 characters after the five of the prefix) was found in a range answer.
    // Padding lines carry a count of 0 and do not count.
    static u64 count_in_range_response(StringView hash_suffix, StringView response);

    struct Result {
        // How often each found password was seen in breaches, by the ID of its saved sign-in.
        HashMap<String, u64> leaked;
        size_t checked { 0 };
        size_t total { 0 };
        bool failed { false };
        UnixDateTime finished_at;
    };

    static PasswordLeakCheck& the();

    bool is_running() const { return m_running; }
    // The passwords are hashed at once; only the hashes are kept while the check runs, and none once it is done.
    void start(Vector<std::pair<String, String>> logins_and_passwords, Function<void(size_t checked, size_t total)> on_progress, Function<void(Result const&)> on_done);
    Optional<Result> const& last_result() const { return m_last_result; }
    void forget();

private:
    void ask_next();
    void finish();

    struct Pending {
        String prefix;
        // The suffix of each sign-in's hash, by its ID.
        Vector<std::pair<String, String>> suffixes;
    };

    bool m_running { false };
    u64 m_generation { 0 };
    Vector<Pending> m_pending;
    size_t m_in_flight { 0 };
    Result m_result;
    Optional<Result> m_last_result;
    Function<void(size_t, size_t)> m_on_progress;
    Function<void(Result const&)> m_on_done;
};

}
