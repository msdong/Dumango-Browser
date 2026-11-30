import { showSiteFavicon } from "./site-favicons.js";

import { getByteFormatter } from "../../utils.js";
import { registerDialogDeepLink } from "./dialog-deep-link.js";

const byteFormatter = getByteFormatter(unit => {
    return {
        unitDisplay: unit === "byte" ? "long" : "short",
        maximumFractionDigits: 1,
    };
});

const siteDataSettings = document.querySelector("#site-data-settings");
const siteDataDialog = document.querySelector("#site-data-dialog");
const siteDataClose = document.querySelector("#site-data-close");
const siteDataSearch = document.querySelector("#site-data-search");
const siteDataSummary = document.querySelector("#site-data-summary");
const siteDataList = document.querySelector("#site-data-list");
const siteDataRemoveShown = document.querySelector("#site-data-remove-shown");

const REMOVE_ICON =
    '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="2" aria-hidden="true"><path d="M3 3l10 10M13 3L3 13" /></svg>';

let SITES = null;
let confirmTimer = null;

function describeSite(site) {
    const parts = [];
    if (site.cookies > 0) {
        parts.push(site.cookies === 1 ? "1 Cookie" : `${site.cookies} Cookies`);
    }
    if (site.storageAreas > 0) {
        parts.push(`${byteFormatter.formatBytes(site.storageSize)} gespeichert`);
    }
    // NB: The total says something of its own only beside both kinds of data.
    if (site.cookies > 0 && site.storageAreas > 0) {
        parts.push(`zusammen ${byteFormatter.formatBytes(site.cookieSize + site.storageSize)}`);
    } else if (parts.length === 0) {
        parts.push(byteFormatter.formatBytes(site.cookieSize + site.storageSize));
    }
    return parts.join(" · ");
}

function shownSites() {
    if (!SITES) {
        return [];
    }

    const query = siteDataSearch.value.trim().toLowerCase();
    if (!query) {
        return SITES;
    }
    return SITES.filter(site => site.site.toLowerCase().includes(query));
}

function resetRemoveShown() {
    clearTimeout(confirmTimer);
    confirmTimer = null;
    siteDataRemoveShown.textContent = siteDataSearch.value.trim() ? "Alle angezeigten löschen" : "Alle löschen";
}

function deleteSites(sites) {
    if (sites.length === 0) {
        return;
    }
    ladybird.sendMessage("deleteSiteData", sites);
}

function renderSiteData() {
    const sites = shownSites();
    siteDataList.replaceChildren();
    resetRemoveShown();
    siteDataRemoveShown.disabled = sites.length === 0;

    if (!SITES) {
        siteDataSummary.textContent = "Daten werden gelesen…";
        return;
    }

    const totalSize = sites.reduce((sum, site) => sum + site.cookieSize + site.storageSize, 0);
    if (SITES.length === 0) {
        siteDataSummary.textContent = "Keine Website hat Daten gespeichert.";
    } else if (sites.length === 0) {
        siteDataSummary.textContent = "Keine Website passt zur Suche.";
    } else {
        const count = sites.length === 1 ? "1 Website" : `${sites.length} Websites`;
        siteDataSummary.textContent = `${count} · ${byteFormatter.formatBytes(totalSize)}`;
    }

    for (const site of sites) {
        const item = document.createElement("div");
        item.className = "dialog-list-item";
        item.setAttribute("role", "listitem");
        item.dataset.site = site.site;

        const tile = document.createElement("span");
        tile.className = "site-data-tile";
        tile.setAttribute("aria-hidden", "true");
        tile.textContent = site.site.replace(/^www\./, "").charAt(0);
        showSiteFavicon(tile, site.site);

        const label = document.createElement("div");
        label.className = "dialog-list-item-label";
        label.textContent = site.site;
        label.title = site.site;

        const description = document.createElement("p");
        description.className = "description";
        description.textContent = describeSite(site);
        label.appendChild(description);

        const remove = document.createElement("button");
        remove.className = "dialog-button";
        remove.title = `Daten von ${site.site} löschen`;
        remove.setAttribute("aria-label", remove.title);
        remove.innerHTML = REMOVE_ICON;
        remove.addEventListener("click", () => {
            deleteSites([site.site]);
        });

        item.append(tile, label, remove);
        siteDataList.appendChild(item);
    }
}

function loadSiteData() {
    SITES = null;
    siteDataSearch.value = "";
    renderSiteData();
    ladybird.sendMessage("loadSiteData");
}

registerDialogDeepLink({
    hash: "siteData",
    tab: "privacy",
    dialog: siteDataDialog,
    onOpen: loadSiteData,
});

siteDataSettings.addEventListener("click", () => {
    location.hash = "siteData";
});

siteDataClose.addEventListener("click", () => {
    siteDataDialog.close();
});

siteDataSearch.addEventListener("input", renderSiteData);

// Deleting many sites at once asks once more on the button itself.
siteDataRemoveShown.addEventListener("click", () => {
    const sites = shownSites();
    if (sites.length === 0) {
        return;
    }

    if (confirmTimer === null && sites.length > 1) {
        siteDataRemoveShown.textContent = `Daten von ${sites.length} Websites löschen?`;
        confirmTimer = setTimeout(resetRemoveShown, 5000);
        return;
    }

    deleteSites(sites.map(site => site.site));
});

document.addEventListener("WebUIMessage", event => {
    if (event.detail.name === "siteData") {
        SITES = event.detail.data;
        if (siteDataDialog.open) {
            renderSiteData();
        }
    }
});
