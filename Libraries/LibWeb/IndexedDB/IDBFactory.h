/*
 * Copyright (c) 2024, Shannon Booth <shannon@serenityos.org>
 * Copyright (c) 2024-2025, stelar7 <dudedbz@gmail.com>
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibJS/Forward.h>
#include <LibWeb/Bindings/IDBFactory.h>
#include <LibWeb/Bindings/RustInterface.h>
#include <LibWeb/Export.h>
#include <LibWeb/Forward.h>

namespace Web::IndexedDB {

// Writes the databases of this thread that changed and have not been written to the profile yet, as when a page goes
// away.
WEB_API void store_changed_databases_now();
// Lets go of what stores the changed databases later, for an agent that ends.
WEB_API void forget_storing_timer_of_this_agent();

// https://w3c.github.io/IndexedDB/#idbfactory
// The C++ side of an IDBFactory, which is implemented in Rust (Libraries/LibWeb/Bindings/Rust/src/indexed_db).
class WEB_API IDBFactory : public Bindings::RustInterfaceCell {
    WEB_RUST_INTERFACE(IDBFactory, idb_factory)

public:
    [[nodiscard]] static GC::Ref<IDBFactory> create(JS::Realm&);
};

// https://w3c.github.io/IndexedDB/#cleanup-indexed-database-transactions
bool cleanup_indexed_database_transactions(HTML::EventLoop&);

// Runs close a database connection with every connection of the realm's global object whose close pending flag is
// unset.
WEB_API void close_all_database_connections(JS::Realm&);

}
