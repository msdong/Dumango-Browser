/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Math.h>

#include <LibWeb/Bindings/BatteryManager.h>
#include <LibWeb/DOM/EventTarget.h>
#include <LibWeb/Forward.h>

namespace Web::BatteryStatus {

// https://w3c.github.io/battery/#the-batterymanager-interface
// The battery of the device stays private: every page sees a fully charged battery on mains power, which is what the
// specification asks for when a user agent does not report the battery status, so the battery cannot tell sites apart
// or track a user across them.
class BatteryManager final : public DOM::EventTarget {
    WEB_WRAPPABLE(BatteryManager, DOM::EventTarget);
    GC_DECLARE_ALLOCATOR(BatteryManager);

public:
    [[nodiscard]] static GC::Ref<BatteryManager> create(HTML::Window&);
    virtual ~BatteryManager() override;

    bool charging() const { return true; }
    double charging_time() const { return 0; }
    double discharging_time() const { return AK::Infinity<double>; }
    double level() const { return 1.0; }

#define __ENUMERATE(attribute_name, event_name)       \
    void set_##attribute_name(WebIDL::CallbackType*); \
    WebIDL::CallbackType* attribute_name();
    __ENUMERATE(onchargingchange, chargingchange)
    __ENUMERATE(onchargingtimechange, chargingtimechange)
    __ENUMERATE(ondischargingtimechange, dischargingtimechange)
    __ENUMERATE(onlevelchange, levelchange)
#undef __ENUMERATE

private:
    explicit BatteryManager(HTML::Window&);

    virtual void visit_edges(GC::Cell::Visitor&) override;
    virtual GC::Ptr<Bindings::Wrappable> relevant_global_impl() const override;

    GC::Ref<HTML::Window> m_window;
};

}
