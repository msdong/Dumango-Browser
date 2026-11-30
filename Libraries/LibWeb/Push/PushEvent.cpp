/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibGC/Heap.h>
#include <LibWeb/FileAPI/Blob.h>
#include <LibWeb/HTML/Scripting/Environments.h>
#include <LibWeb/Infra/JSON.h>
#include <LibWeb/Push/PushEvent.h>
#include <LibWeb/ServiceWorker/EventNames.h>
#include <LibWeb/WebIDL/AbstractOperations.h>

namespace Web::Push {

GC_DEFINE_ALLOCATOR(PushMessageData);
GC_DEFINE_ALLOCATOR(PushEvent);

GC::Ref<PushMessageData> PushMessageData::create(ByteBuffer bytes)
{
    return GC::Heap::the().allocate<PushMessageData>(move(bytes));
}

// https://w3c.github.io/push-api/#dom-pushmessagedata-arraybuffer
GC::Ref<JS::ArrayBuffer> PushMessageData::array_buffer() const
{
    auto& realm = HTML::current_settings_object().realm();
    return JS::ArrayBuffer::create(realm, MUST(ByteBuffer::copy(m_bytes)));
}

// https://w3c.github.io/push-api/#dom-pushmessagedata-blob
GC::Ref<FileAPI::Blob> PushMessageData::blob() const
{
    return FileAPI::Blob::create(MUST(ByteBuffer::copy(m_bytes)), Utf16String {});
}

// https://w3c.github.io/push-api/#dom-pushmessagedata-bytes
GC::Ref<JS::Uint8Array> PushMessageData::bytes() const
{
    auto& realm = HTML::current_settings_object().realm();
    auto buffer = array_buffer();
    return JS::Uint8Array::create(realm, buffer->byte_length(), buffer);
}

// https://w3c.github.io/push-api/#dom-pushmessagedata-json
WebIDL::ExceptionOr<JS::Value> PushMessageData::json() const
{
    auto& realm = HTML::current_settings_object().realm();
    return Infra::parse_json_bytes_to_javascript_value(realm, m_bytes);
}

// https://w3c.github.io/push-api/#dom-pushmessagedata-text
String PushMessageData::text() const
{
    // NB: UTF-8 decode, which replaces what is not UTF-8.
    return String::from_utf8_with_replacement_character(StringView { m_bytes.bytes() });
}

GC::Ref<PushEvent> PushEvent::create(Utf16FlyString const& event_name, PushEventInit const& event_init, HighResolutionTime::DOMHighResTimeStamp time_stamp)
{
    return GC::Heap::the().allocate<PushEvent>(event_name, event_init, time_stamp);
}

GC::Ref<PushEvent> PushEvent::create_for_message(Optional<ByteBuffer> data, HighResolutionTime::DOMHighResTimeStamp time_stamp)
{
    auto event = create(ServiceWorker::EventNames::push, {}, time_stamp);
    if (data.has_value())
        event->m_data = PushMessageData::create(data.release_value());
    return event;
}

// https://w3c.github.io/push-api/#pushevent-interface (constructor)
PushEvent::PushEvent(Utf16FlyString const& event_name, PushEventInit const& event_init, HighResolutionTime::DOMHighResTimeStamp time_stamp)
    : ServiceWorker::ExtendableEvent(event_name, event_init, time_stamp)
{
    // 1. If eventInitDict's data member is present, set the event's data attribute to a new PushMessageData with bytes
    //    being the result of extracting a byte sequence from it.
    if (!event_init.data.has_value())
        return;
    auto bytes = event_init.data->visit(
        [](Utf16String const& text) { auto utf8 = text.to_utf8(); return MUST(ByteBuffer::copy(utf8.bytes())); },
        [](auto const& buffer_source) { return WebIDL::get_buffer_source_copy(*buffer_source).release_value_but_fixme_should_propagate_errors(); });
    m_data = PushMessageData::create(move(bytes));
}

void PushEvent::visit_edges(Cell::Visitor& visitor)
{
    Base::visit_edges(visitor);
    visitor.visit(m_data);
}

}
