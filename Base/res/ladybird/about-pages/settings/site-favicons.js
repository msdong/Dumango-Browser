/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// The lists of sites in the settings show each site's own favicon, as the browser stored it while the user visited the
// site. It comes from the history on this device: the settings ask no website for one, which would tell it that it is
// listed here. A site the browser has no favicon for keeps its tile with the first letter.

const tilesByHost = new Map();
const known = new Map();
const asked = new Set();
let pending = new Set();
let scheduled = false;

function hostOf(site) {
    let host = String(site ?? "").trim();
    try {
        if (host.includes("://")) host = new URL(host).hostname;
    } catch {}
    // NB: A site given as host:port, or with a path, is looked up by its host.
    host = host.replace(/[:/].*$/, "").replace(/^\[|\]$/g, "").toLowerCase();
    return host;
}

function apply(tile, dataURL) {
    if (!tile.isConnected && tile.dataset.faviconApplied) return;
    const image = document.createElement("img");
    image.src = dataURL;
    image.alt = "";
    image.decoding = "async";
    image.className = "site-favicon";
    // NB: An image that cannot be shown leaves the letter as it was.
    image.addEventListener("error", () => image.remove());
    tile.replaceChildren(image);
    tile.classList.add("has-favicon");
    tile.dataset.faviconApplied = "true";
}

function requestPending() {
    scheduled = false;
    const hosts = [...pending].filter(host => !asked.has(host));
    pending = new Set();
    if (hosts.length === 0) return;
    for (const host of hosts) asked.add(host);
    ladybird.sendMessage("loadSiteFavicons", hosts);
}

export function showSiteFavicon(tile, site) {
    const host = hostOf(site);
    if (!host) return;
    if (known.has(host)) {
        apply(tile, known.get(host));
        return;
    }
    if (!tilesByHost.has(host)) tilesByHost.set(host, new Set());
    tilesByHost.get(host).add(tile);
    if (asked.has(host)) return;
    pending.add(host);
    if (!scheduled) {
        scheduled = true;
        // NB: A list asks for all its sites at once.
        queueMicrotask(requestPending);
    }
}

document.addEventListener("WebUIMessage", event => {
    if (event.detail.name !== "siteFavicons") return;
    for (const [host, dataURL] of Object.entries(event.detail.data ?? {})) {
        if (typeof dataURL !== "string" || !dataURL.startsWith("data:image/png;base64,")) continue;
        known.set(host, dataURL);
        for (const tile of tilesByHost.get(host) ?? []) apply(tile, dataURL);
        tilesByHost.delete(host);
    }
});
