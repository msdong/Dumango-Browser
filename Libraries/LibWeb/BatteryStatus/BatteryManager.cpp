/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibGC/Heap.h>
#include <LibWeb/BatteryStatus/BatteryManager.h>
#include <LibWeb/HTML/EventNames.h>
#include <LibWeb/HTML/Window.h>

namespace Web::BatteryStatus {

GC_DEFINE_ALLOCATOR(BatteryManager);

GC::Ref<BatteryManager> BatteryManager::create(HTML::Window& window)
{
    return GC::Heap::the().allocate<BatteryManager>(window);
}

BatteryManager::BatteryManager(HTML::Window& window)
    : m_window(window)
{
}

BatteryManager::~BatteryManager() = default;

void BatteryManager::visit_edges(GC::Cell::Visitor& visitor)
{
    Base::visit_edges(visitor);
    visitor.visit(m_window);
}

GC::Ptr<Bindings::Wrappable> BatteryManager::relevant_global_impl() const
{
    return m_window;
}

#define __ENUMERATE(attribute_name, event_name)                                  \
    void BatteryManager::set_##attribute_name(WebIDL::CallbackType* value)       \
    {                                                                            \
        set_event_handler_attribute(HTML::EventNames::event_name, value);        \
    }                                                                            \
    WebIDL::CallbackType* BatteryManager::attribute_name()                       \
    {                                                                            \
        return event_handler_attribute(HTML::EventNames::event_name);            \
    }
__ENUMERATE(onchargingchange, chargingchange)
__ENUMERATE(onchargingtimechange, chargingtimechange)
__ENUMERATE(ondischargingtimechange, dischargingtimechange)
__ENUMERATE(onlevelchange, levelchange)
#undef __ENUMERATE

}
