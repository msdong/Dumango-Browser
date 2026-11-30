/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

import { showSiteFavicon } from "./site-favicons.js";

const list = document.querySelector("#push-subscriptions-list");
const empty = document.querySelector("#push-subscriptions-empty");
const toggle = document.querySelector("#push-messages-toggle");

toggle.addEventListener("change", () => ladybird.sendMessage("setPushMessagesEnabled", toggle.checked));

const dateFormat = new Intl.DateTimeFormat("de-DE", { dateStyle: "medium" });

function createRow(subscription) {
    const row = document.createElement("div");
    const host = new URL(subscription.scope).host;

    const tile = document.createElement("span");
    tile.className = "letter-tile";
    tile.setAttribute("aria-hidden", "true");
    tile.textContent = host.charAt(0).toUpperCase();
    showSiteFavicon(tile, subscription.scope);

    const name = document.createElement("span");
    name.className = "item-name";
    name.textContent = host;
    name.title = `${subscription.scope}, seit ${dateFormat.format(new Date(subscription.createdAt))}`;

    const remove = document.createElement("button");
    remove.className = "link-button";
    remove.textContent = "Entfernen";
    remove.setAttribute("aria-label", `Push-Nachrichten von ${host} entfernen`);
    remove.addEventListener("click", () => ladybird.sendMessage("removePushSubscription", subscription.scope));

    row.append(tile, name, remove);
    return row;
}

function render(subscriptions) {
    const sorted = [...subscriptions].sort((a, b) => a.scope.localeCompare(b.scope, "de"));
    list.replaceChildren(...sorted.map(createRow));
    list.hidden = sorted.length === 0;
    empty.hidden = sorted.length !== 0;
}

document.addEventListener("WebUIMessage", event => {
    if (event.detail.name !== "pushSubscriptions") return;
    const state = event.detail.data ?? {};
    toggle.checked = state.enabled !== false;
    render(state.subscriptions ?? []);
});

document.addEventListener("WebUILoaded", () => ladybird.sendMessage("loadPushSubscriptions"));
