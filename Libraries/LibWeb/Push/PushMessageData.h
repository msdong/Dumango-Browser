/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <LibJS/Runtime/ArrayBuffer.h>
#include <LibJS/Runtime/TypedArray.h>
#include <LibWeb/Bindings/PushMessageData.h>
#include <LibWeb/Bindings/Wrappable.h>
#include <LibWeb/Forward.h>
#include <LibWeb/WebIDL/ExceptionOr.h>

namespace Web::Push {

// https://w3c.github.io/push-api/#pushmessagedata-interface
class PushMessageData final : public Bindings::GCAllocatedWrappable {
    WEB_WRAPPABLE(PushMessageData, Bindings::GCAllocatedWrappable);
    GC_DECLARE_ALLOCATOR(PushMessageData);

public:
    static GC::Ref<PushMessageData> create(ByteBuffer);

    GC::Ref<JS::ArrayBuffer> array_buffer() const;
    GC::Ref<FileAPI::Blob> blob() const;
    GC::Ref<JS::Uint8Array> bytes() const;
    WebIDL::ExceptionOr<JS::Value> json() const;
    String text() const;

private:
    explicit PushMessageData(ByteBuffer bytes)
        : m_bytes(move(bytes))
    {
    }

    ByteBuffer m_bytes;
};

}
