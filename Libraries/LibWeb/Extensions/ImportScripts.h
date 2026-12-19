/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/String.h>
#include <LibJS/Forward.h>
#include <LibWeb/Forward.h>

namespace Web::Extensions {

// https://developer.chrome.com/docs/extensions/develop/migrate/to-service-workers: the background page that runs an
// extension's service worker gives it importScripts(), which runs the extension's own scripts at once and in order,
// as a worker's does. Only files of the same extension are allowed, so its content security policy keeps its meaning.
void install_import_scripts(JS::Realm&, HTML::Window&, DOM::Document&, String const& extension_id);

}
