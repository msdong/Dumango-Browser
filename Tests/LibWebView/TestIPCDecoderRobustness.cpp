/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/ByteBuffer.h>
#include <AK/Queue.h>
#include <LibIPC/Attachment.h>
#include <LibTest/TestCase.h>
#include <RequestServer/RequestServerEndpoint.h>
#include <WebContent/WebContentClientEndpoint.h>
#include <WebContent/WebUIClientEndpoint.h>
#include <WebContent/WebWorkerClientEndpoint.h>

// A renderer taken over by a page can send its peers any bytes. Each endpoint that hears from renderers decodes every
// message they could send without crashing: here, messages of every ID with random and cut-off contents, as a fuzzer
// would make them, run with each build. Meta/Fuzzers has the same decoders for a fuzzer to run for longer.

namespace {

// NB: A fixed seed, so that a failure comes back every time.
struct Random {
    u64 state { 0x9e3779b97f4a7c15 };

    u64 next()
    {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        return state;
    }
};

}

template<typename Endpoint>
static void decode_random_messages(u32 magic, i32 highest_message_id)
{
    Random random;
    for (i32 message_id = 0; message_id <= highest_message_id + 1; ++message_id) {
        for (size_t round = 0; round < 2000; ++round) {
            auto length = random.next() % (round < 500 ? 16 : 512);
            auto buffer = MUST(ByteBuffer::create_uninitialized(8 + length));
            memcpy(buffer.data(), &magic, sizeof(magic));
            memcpy(buffer.data() + 4, &message_id, sizeof(message_id));
            for (size_t i = 0; i < length; ++i) {
                // NB: Small numbers are more likely, as lengths and counts read from them make a decoder go further.
                auto value = random.next();
                buffer[8 + i] = (value & 3) == 0 ? static_cast<u8>(value >> 8) : static_cast<u8>((value >> 8) & 7);
            }
            Queue<IPC::Attachment> attachments;
            (void)Endpoint::decode_message(buffer.bytes(), attachments);
        }
    }
}

TEST_CASE(request_server_decodes_any_message_from_a_renderer)
{
    decode_random_messages<RequestServerEndpoint>(RequestServerEndpoint::static_magic(), 64);
}

TEST_CASE(browser_decodes_any_message_from_a_renderer)
{
    decode_random_messages<WebContentClientEndpoint>(WebContentClientEndpoint::static_magic(), 512);
}

TEST_CASE(browser_decodes_any_message_from_a_settings_page)
{
    decode_random_messages<WebUIClientEndpoint>(WebUIClientEndpoint::static_magic(), 64);
}

TEST_CASE(browser_decodes_any_message_from_a_worker)
{
    decode_random_messages<WebWorkerClientEndpoint>(WebWorkerClientEndpoint::static_magic(), 128);
}
