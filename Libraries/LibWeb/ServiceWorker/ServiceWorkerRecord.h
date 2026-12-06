/*
 * Copyright (c) 2024, Andrew Kaster <andrew@ladybird.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/RefCounted.h>
#include <AK/Weakable.h>
#include <AK/String.h>
#include <LibGC/Root.h>
#include <LibURL/URL.h>
#include <LibWeb/Bindings/ServiceWorker.h>
#include <LibWeb/Bindings/Worker.h>
#include <LibWeb/Forward.h>
#include <LibWeb/HTML/WorkerAgentParent.h>
#include <LibWeb/ServiceWorker/FetchEventData.h>

namespace Web::ServiceWorker {

// https://w3c.github.io/ServiceWorker/#dfn-service-worker
// This class corresponds to "service worker", not "ServiceWorker"
// FIXME: This should be owned and managed at the user agent level
// FIXME: A lot of the fields for this struct actually need to live in the Agent for the service worker
struct ServiceWorkerRecord : public RefCounted<ServiceWorkerRecord>
    , public Weakable<ServiceWorkerRecord> {
    // https://w3c.github.io/ServiceWorker/#dfn-state
    // A service worker has an associated state, which is one of "parsed", "installing", "installed", "activating", "activated", and "redundant". It is initially "parsed".
    ServiceWorkerState state = ServiceWorkerState::Parsed;

    // https://w3c.github.io/ServiceWorker/#dfn-script-url
    // A service worker has an associated script url (a URL).
    URL::URL script_url;

    // https://w3c.github.io/ServiceWorker/#dfn-type
    // A service worker has an associated type which is either "classic" or "module". Unless stated otherwise, it is "classic".
    WorkerType worker_type = WorkerType::Classic;

    // NB: The SHA-256 digest of the script resource's body, which an update compares instead of the bytes.
    Optional<String> script_digest;

    // https://w3c.github.io/ServiceWorker/#dfn-script-resource
    // NB: The script the Update algorithm fetched, which the profile keeps with the registration.
    Optional<ServiceWorkerScriptResource> script_resource;

    // https://w3c.github.io/ServiceWorker/#dfn-script-resource-map: the scripts besides the main one.
    Vector<ServiceWorkerScriptResource> imported_scripts;

    // Whether the script resource and the script resource map hold every script the worker runs, as they do for a
    // worker this browser installed. A worker kept by an older version fetches its scripts as it starts.
    bool keeps_all_scripts { false };

    // https://w3c.github.io/ServiceWorker/#dfn-classic-scripts-imported-flag
    // A service worker has an associated classic scripts imported flag. It is initially unset.
    bool classic_scripts_imported { false };

    // https://w3c.github.io/ServiceWorker/#service-worker-skip-waiting-flag
    bool skip_waiting { false };

    // The worker agent that runs the service worker, while it runs.
    GC::Root<HTML::WorkerAgentParent> agent;

    // The port the page side of the worker talks through, while it runs.
    GC::Root<HTML::MessagePort> outside_port;

    // FIXME: A lot more fields after this...
};

}
