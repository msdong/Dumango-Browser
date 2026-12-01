/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <LibWeb/Bindings/Wrappable.h>
#include <LibWeb/Forward.h>
#include <AK/Utf16String.h>
#include <LibJS/Runtime/Value.h>

namespace Web::HTML {

// https://wicg.github.io/ua-client-hints/#navigatoruadata
// Everything it tells follows from the User-Agent string, which is frozen per platform already, so that it adds
// nothing a page could tell users apart by.
class NavigatorUAData final : public Bindings::GCAllocatedWrappable {
    WEB_WRAPPABLE(NavigatorUAData, Bindings::GCAllocatedWrappable);
    GC_DECLARE_ALLOCATOR(NavigatorUAData);

public:
    [[nodiscard]] static GC::Ref<NavigatorUAData> create(Window&);
    virtual ~NavigatorUAData() override = default;

    JS::Value brands();
    bool mobile() const;
    Utf16String platform() const;
    GC::Ref<WebIDL::Promise> get_high_entropy_values(Vector<Utf16String> const& hints);
    JS::Value to_json();

private:
    explicit NavigatorUAData(Window&);

    virtual void visit_edges(GC::Cell::Visitor&) override;

    ByteString user_agent() const;
    ByteString major_version() const;
    GC::Ref<JS::Array> create_brand_list(bool full_versions) const;

    GC::Ref<Window> m_window;
    GC::Ptr<JS::Array> m_brands;
};

}
