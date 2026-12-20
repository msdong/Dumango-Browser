/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Error.h>
#include <AK/Function.h>
#include <AK/RefPtr.h>
#include <AK/String.h>
#include <AK/Vector.h>
#include <LibCore/Forward.h>
#include <LibWebView/Export.h>
#include <LibWebView/Forward.h>

namespace WebView {

struct ExtensionManifest;

// Whether an update asks for nothing the installed version does not have: no new permissions and no new sites.
WEBVIEW_API bool extension_update_keeps_access(ExtensionManifest const& installed, ExtensionManifest const& update);

// Keeps extensions from the Chrome Web Store up to date, as Chrome does: a few minutes after the start and then every
// five hours. Only files the store signed for the same extension are installed. An update that asks for more than the
// installed version waits until the user agrees to it in the settings.
class WEBVIEW_API ExtensionUpdater {
public:
    static ExtensionUpdater& the();

    void start();
    // Checks every extension from the store now; tells how many were updated, or the first error.
    void check_now(Function<void(ErrorOr<size_t>)> on_complete = {});
    bool is_checking() const { return m_checking; }

private:
    ExtensionUpdater() = default;
    void check_next();
    void finish();

    RefPtr<Core::Timer> m_timer;
    bool m_checking { false };
    Vector<String> m_queue;
    size_t m_updated { 0 };
    Optional<StringView> m_first_error;
    Vector<Function<void(ErrorOr<size_t>)>> m_waiting;
};

}
