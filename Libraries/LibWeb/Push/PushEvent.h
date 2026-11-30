/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <LibJS/Runtime/ArrayBuffer.h>
#include <LibJS/Runtime/TypedArray.h>
#include <LibWeb/Bindings/PushEvent.h>
#include <LibWeb/Export.h>
#include <LibWeb/Push/PushMessageData.h>
#include <LibWeb/ServiceWorker/ExtendableEvent.h>
#include <LibWeb/WebIDL/ExceptionOr.h>

namespace Web::Push {

using Bindings::PushEventInit;

// https://w3c.github.io/push-api/#pushevent-interface
class WEB_API PushEvent final : public ServiceWorker::ExtendableEvent {
    WEB_WRAPPABLE(PushEvent, ServiceWorker::ExtendableEvent);
    GC_DECLARE_ALLOCATOR(PushEvent);

public:
    [[nodiscard]] static GC::Ref<PushEvent> create(Utf16FlyString const& event_name, PushEventInit const&, HighResolutionTime::DOMHighResTimeStamp);
    // The event the browser fires for a push message, with its decrypted data if it has any.
    [[nodiscard]] static GC::Ref<PushEvent> create_for_message(Optional<ByteBuffer> data, HighResolutionTime::DOMHighResTimeStamp);

    GC::Ptr<PushMessageData> data() const { return m_data; }

private:
    PushEvent(Utf16FlyString const& event_name, PushEventInit const&, HighResolutionTime::DOMHighResTimeStamp);
    virtual void visit_edges(Cell::Visitor&) override;

    GC::Ptr<PushMessageData> m_data;
};

}
