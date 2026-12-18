/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibWeb/CSS/StyleValues/ImageStyleValue.h>
#include <LibWeb/HTML/DecodedImageData.h>

// See HTML/ImageFrameDiscard.h. An image that CSS paints, e.g. as a background, is one resource for all elements of a
// document that paint it. Its frame may go once all of them are far from the viewport, and comes back once any of them
// comes near, which their document watches for.

namespace Web::CSS {

template<typename Callback>
void ImageStyleValueResource::for_each_client(Callback callback) const
{
    // NB: A style value may be shared by documents, whose clients have resources of their own.
    Vector<ImageStyleValue::Client*> clients;
    for (auto const& registration : m_registration_counts_by_image_style_value) {
        for (auto* client : registration.key->m_clients) {
            if (client->resource() == this)
                clients.append(client);
        }
    }
    for (auto* client : clients)
        callback(*client);
}

bool ImageStyleValueResource::decoded_image_data_frame_may_be_discarded_while_rendered() const
{
    bool has_clients = false;
    bool all_let_frame_go = true;
    for_each_client([&](ImageStyleValue::Client const& client) {
        has_clients = true;
        if (!client.image_frame_may_be_discarded_far_away())
            all_let_frame_go = false;
    });
    return has_clients && all_let_frame_go;
}

void ImageStyleValueResource::decoded_image_data_frame_was_discarded()
{
    m_frame_was_discarded_far_away = true;
    for_each_client([](ImageStyleValue::Client& client) {
        client.image_frame_was_discarded_far_away();
    });
}

void ImageStyleValueResource::tell_clients_frame_is_wanted_again()
{
    for_each_client([](ImageStyleValue::Client& client) {
        client.image_frame_is_wanted_again();
    });
}

void ImageStyleValueResource::discarded_frame_came_near_the_viewport(bool is_in_view)
{
    if (!exchange(m_frame_was_discarded_far_away, false))
        return;
    auto image_data = decoded_image_data();
    if (!image_data)
        return;

    // NB: An image that is in view already, e.g. after a jump to another part of the page, is decoded now, as its
    //     clients paint it in this update. Others are decoded while the page goes on, and painted once they are.
    if (is_in_view || image_data->current_frame_if_decoded().has_value()) {
        tell_clients_frame_is_wanted_again();
        notify_image_style_values_did_update();
        return;
    }
    // NB: The clients paint with the frame once it was decoded, as the image data tells us then.
    tell_clients_frame_is_wanted_again();
    image_data->decode_discarded_frame_ahead();
}

void ImageStyleValueResource::redecode_discarded_frame_now()
{
    if (!exchange(m_frame_was_discarded_far_away, false))
        return;
    tell_clients_frame_is_wanted_again();
    notify_image_style_values_did_update();
}

}
