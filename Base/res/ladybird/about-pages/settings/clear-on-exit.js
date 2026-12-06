import { registerDialogDeepLink } from "./dialog-deep-link.js";

// What the browser deletes when it quits: kinds of data for all sites, and single sites whose data always goes or
// always stays.

const toggles = {
    siteData: document.querySelector("#clear-on-exit-site-data"),
    cache: document.querySelector("#clear-on-exit-cache"),
    history: document.querySelector("#clear-on-exit-history"),
    downloadHistory: document.querySelector("#clear-on-exit-download-history"),
};
const sitesSummary = document.querySelector("#clear-on-exit-sites-summary");
const sitesButton = document.querySelector("#clear-on-exit-sites-settings");
const sitesDialog = document.querySelector("#clear-on-exit-sites-dialog");
const sitesClose = document.querySelector("#clear-on-exit-sites-close");
const sitesHint = document.querySelector("#clear-on-exit-sites-hint");
const sitesList = document.querySelector("#clear-on-exit-sites-list");
const sitesInput = document.querySelector("#clear-on-exit-sites-input");
const sitesDecision = document.querySelector("#clear-on-exit-sites-decision");
const sitesAdd = document.querySelector("#clear-on-exit-sites-add");
const sitesError = document.querySelector("#clear-on-exit-sites-error");

const REMOVE_ICON =
    '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="2" aria-hidden="true"><path d="M3 3l10 10M13 3L3 13" /></svg>';

let state = { siteData: false, cache: false, history: false, downloadHistory: false, deleteSites: [], keepSites: [] };

function countText(count, one, many) {
    return count === 1 ? `1 ${one}` : `${count} ${many}`;
}

function renderSummary() {
    const parts = [];
    if (state.deleteSites.length > 0) parts.push(`${countText(state.deleteSites.length, "Website", "Websites")} löschen`);
    if (state.keepSites.length > 0) parts.push(`${countText(state.keepSites.length, "Website", "Websites")} behalten`);
    sitesSummary.textContent =
        parts.length > 0 ? parts.join(", ") : "Für einzelne Websites immer löschen oder immer behalten.";
}

function renderDialog() {
    sitesHint.textContent = state.siteData
        ? "Beim Beenden gehen die Daten aller Websites. Websites mit „Behalten“ bleiben angemeldet."
        : "Beim Beenden gehen nur die Daten der Websites mit „Löschen“.";
    sitesDecision.value = state.siteData ? "keep" : "delete";

    sitesList.replaceChildren();
    const entries = [
        ...state.deleteSites.map(site => ({ site, value: "delete" })),
        ...state.keepSites.map(site => ({ site, value: "keep" })),
    ].sort((a, b) => a.site.localeCompare(b.site));

    if (entries.length === 0) {
        const placeholder = document.createElement("div");
        placeholder.className = "dialog-list-item-placeholder";
        placeholder.textContent = "Noch keine Website eingetragen.";
        sitesList.appendChild(placeholder);
        return;
    }

    for (const entry of entries) {
        const row = document.createElement("div");
        row.className = "dialog-list-item";
        const label = document.createElement("span");
        label.className = "dialog-list-item-label";
        label.textContent = entry.site;
        const decision = document.createElement("select");
        decision.setAttribute("aria-label", `Was mit den Daten von ${entry.site} geschieht`);
        decision.add(new Option("Löschen", "delete"));
        decision.add(new Option("Behalten", "keep"));
        decision.value = entry.value;
        decision.addEventListener("change", () => {
            ladybird.sendMessage("setSiteClearOnExit", { site: entry.site, value: decision.value });
        });
        const remove = document.createElement("button");
        remove.className = "dialog-button";
        remove.innerHTML = REMOVE_ICON;
        remove.title = "Entfernen";
        remove.setAttribute("aria-label", `${entry.site} entfernen`);
        remove.addEventListener("click", () => {
            ladybird.sendMessage("setSiteClearOnExit", { site: entry.site, value: "default" });
        });
        row.append(label, decision, remove);
        sitesList.appendChild(row);
    }
}

function load(clearOnExit) {
    state = {
        siteData: clearOnExit.siteData === true,
        cache: clearOnExit.cache === true,
        history: clearOnExit.history === true,
        downloadHistory: clearOnExit.downloadHistory === true,
        deleteSites: Array.isArray(clearOnExit.deleteSites) ? clearOnExit.deleteSites : [],
        keepSites: Array.isArray(clearOnExit.keepSites) ? clearOnExit.keepSites : [],
    };
    for (const [key, toggle] of Object.entries(toggles)) toggle.checked = state[key];
    renderSummary();
    if (sitesDialog.open) renderDialog();
}

// A host name, an address or a domain with at least one dot; the browser keeps its registrable domain.
function looksLikeSite(text) {
    if (!text || /\s/.test(text)) return false;
    try {
        const url = new URL(text.includes("://") ? text : `https://${text}/`);
        return (url.protocol === "https:" || url.protocol === "http:") && (url.hostname.includes(".") || url.hostname === "localhost");
    } catch {
        return false;
    }
}

function addSite() {
    const text = sitesInput.value.trim();
    if (!looksLikeSite(text)) {
        sitesError.textContent = "Bitte eine Website wie example.com eingeben.";
        sitesError.hidden = false;
        return;
    }
    sitesError.hidden = true;
    ladybird.sendMessage("setSiteClearOnExit", { site: text, value: sitesDecision.value });
    sitesInput.value = "";
    sitesInput.focus();
}

for (const [key, toggle] of Object.entries(toggles)) {
    toggle.addEventListener("change", () => {
        ladybird.sendMessage("setClearOnExit", { [key]: toggle.checked });
    });
}

registerDialogDeepLink({
    hash: "clearOnExitSites",
    tab: "privacy",
    dialog: sitesDialog,
    onOpen: () => {
        sitesError.hidden = true;
        renderDialog();
    },
});

sitesButton.addEventListener("click", () => {
    location.hash = "clearOnExitSites";
});
sitesClose.addEventListener("click", () => sitesDialog.close());
sitesAdd.addEventListener("click", addSite);
sitesInput.addEventListener("keydown", event => {
    if (event.key === "Enter") {
        event.preventDefault();
        addSite();
    }
});

document.addEventListener("WebUIMessage", event => {
    if (event.detail.name === "loadSettings" && Object.hasOwn(event.detail.data, "clearOnExit"))
        load(event.detail.data.clearOnExit ?? {});
});
