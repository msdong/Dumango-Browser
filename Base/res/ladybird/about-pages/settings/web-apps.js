/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

import { showSiteFavicon } from "./site-favicons.js";

const webAppsList = document.querySelector("#web-apps-list");
const webAppsEmpty = document.querySelector("#web-apps-empty");

function createWebAppRow(app) {
    const row = document.createElement("div");

    const tile = document.createElement("span");
    tile.className = "letter-tile";
    tile.setAttribute("aria-hidden", "true");
    tile.textContent = app.name.charAt(0).toUpperCase();
    showSiteFavicon(tile, app.startUrl);

    const name = document.createElement("span");
    name.className = "item-name";
    name.textContent = app.name;
    name.title = app.startUrl;

    const open = document.createElement("button");
    open.className = "link-button";
    open.textContent = "Öffnen";
    open.setAttribute("aria-label", `${app.name} öffnen`);
    open.addEventListener("click", () => ladybird.sendMessage("openWebApp", app.id));

    const uninstall = document.createElement("button");
    uninstall.className = "link-button";
    uninstall.textContent = "Deinstallieren";
    uninstall.setAttribute("aria-label", `${app.name} deinstallieren`);
    uninstall.addEventListener("click", () => ladybird.sendMessage("uninstallWebApp", app.id));

    row.append(tile, name, open, uninstall);
    return row;
}

function renderWebApps(apps) {
    const sorted = [...apps].sort((a, b) => a.name.localeCompare(b.name, "de"));
    webAppsList.replaceChildren(...sorted.map(createWebAppRow));
    webAppsList.hidden = sorted.length === 0;
    webAppsEmpty.hidden = sorted.length !== 0;
}

document.addEventListener("WebUIMessage", event => {
    if (event.detail.name === "webApps") renderWebApps(event.detail.data ?? []);
});

document.addEventListener("WebUILoaded", () => ladybird.sendMessage("loadWebApps"));
