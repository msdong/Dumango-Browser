/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/AtomicRefCounted.h>
#include <AK/ByteBuffer.h>
#include <AK/Function.h>
#include <AK/Utf16FlyString.h>
#include <LibWeb/ServiceWorker/FetchEventData.h>
#include <LibWebCommon/HTML/SerializationRecords.h>

namespace Web::HTML {

class DedicatedWorkerThreadLink : public AtomicRefCounted<DedicatedWorkerThreadLink> {
public:
    virtual ~DedicatedWorkerThreadLink() = default;

    virtual void terminate() = 0;
    // Fires a lifecycle event of a service worker; on_done runs on the owner's thread.
    // A push message makes the event a push event, which carries its data.
    virtual void dispatch_service_worker_event(Utf16FlyString type, Function<void(bool succeeded)> on_done, Optional<ServiceWorker::ServiceWorkerPushMessage> push_message = {}) = 0;
    // Fires a fetch event at a service worker; on_done runs on the owner's thread.
    virtual void dispatch_service_worker_fetch(ServiceWorker::ServiceWorkerFetchRequest, Function<void(ServiceWorker::ServiceWorkerFetchOutcome)> on_done) = 0;

    virtual void rtc_transform_init(u64 transform_id, SerializedTransferRecord options_record) = 0;
    virtual void rtc_transform_teardown(u64 transform_id) = 0;
    virtual void rtc_transform_encoded_audio_frame(u64 transform_id, ByteBuffer payload, u32 ssrc, u8 payload_type, u32 rtp_timestamp, u16 sequence_number) = 0;
};

}
