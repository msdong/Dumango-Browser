/*
 * Copyright (c) 2023, Andreas Kling <andreas@ladybird.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibGC/Heap.h>
#include <LibGC/WeakInlines.h>
#include <LibWeb/HTML/DecodedImageData.h>

namespace Web::HTML {

void DecodedImageData::Client::register_with_decoded_image_data_if_needed()
{
    auto const& image_data = decoded_image_data();

    if (!image_data)
        return;

    image_data->m_clients.set(this);
    m_registered_image_data = image_data;

    image_data->on_client_registered();
}

// Clients unregister from their finalizers and destructors, when what leads to their current image data may already
// have been collected. So unregister from the image data we registered with, if it is still alive.
void DecodedImageData::Client::unregister_with_decoded_image_data_if_needed()
{
    if (auto image_data = m_registered_image_data.ptr())
        image_data->m_clients.remove(this);
    m_registered_image_data = nullptr;
}

DecodedImageData::DecodedImageData() = default;

DecodedImageData::~DecodedImageData() = default;

bool DecodedImageData::has_clients_that_may_render() const
{
    for (auto* client : m_clients) {
        if (client->decoded_image_data_may_be_rendered())
            return true;
    }
    return false;
}

bool DecodedImageData::all_rendering_clients_let_frame_be_discarded() const
{
    if (m_clients.is_empty())
        return false;
    for (auto* client : m_clients) {
        if (client->decoded_image_data_may_be_rendered() && !client->decoded_image_data_frame_may_be_discarded_while_rendered())
            return false;
    }
    return true;
}

void DecodedImageData::notify_clients_frame_was_discarded()
{
    // NB: A client may unregister while it is told.
    Vector<Client*> clients;
    clients.ensure_capacity(m_clients.size());
    for (auto* client : m_clients)
        clients.unchecked_append(client);
    for (auto* client : clients) {
        if (m_clients.contains(client))
            client->decoded_image_data_frame_was_discarded();
    }
}

void DecodedImageData::notify_clients_did_update()
{
    for (auto* client : m_clients)
        client->decoded_image_data_did_update();
}

}
