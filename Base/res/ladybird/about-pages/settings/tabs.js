import { showSiteFavicon } from "./site-favicons.js";

const tabLayoutGroup = document.querySelector("#tab-layout-group");
const tabLayoutInputs = tabLayoutGroup.querySelectorAll('input[name="tab-layout"]');
const verticalTabsExpandOnHover = document.querySelector("#vertical-tabs-expand-on-hover");
const verticalTabsPosition = document.querySelector("#vertical-tabs-position");
const showBookmarksBar = document.querySelector("#show-bookmarks-bar");
const memorySaverMode = document.querySelector("#memory-saver-mode");
const tabProcesses = document.querySelector("#tab-processes");
const keepActiveSites = document.querySelector("#keep-active-sites");
const keepActiveSiteInput = document.querySelector("#keep-active-site-input");
const addKeepActiveSite = document.querySelector("#add-keep-active-site");
const keepActiveSiteStatus = document.querySelector("#keep-active-site-status");

let TAB_SETTINGS = {};

const loadFeatures = features => {
    // Without vertical tabs, there is no choice of tab layout to make.
    tabLayoutGroup.classList.toggle("hidden", !features?.verticalTabs);
    if (!features?.verticalTabs) {
        verticalTabsExpandOnHover.parentElement.classList.add("hidden");
        verticalTabsPosition.parentElement.classList.add("hidden");
    }
};

const updateVerticalTabsDependentSettings = () => {
    const verticalTabsEnabled = !!TAB_SETTINGS.verticalTabsEnabled && !tabLayoutGroup.classList.contains("hidden");
    verticalTabsExpandOnHover.parentElement.classList.toggle("hidden", !verticalTabsEnabled);
    // With everything in the sidebar, the sidebar is always on the left.
    verticalTabsPosition.parentElement.classList.toggle(
        "hidden",
        !verticalTabsEnabled || !!TAB_SETTINGS.everythingInSidebar
    );
    showBookmarksBar.parentElement.classList.toggle(
        "hidden",
        verticalTabsEnabled && !!TAB_SETTINGS.everythingInSidebar
    );
};

const tabLayout = () => {
    if (!TAB_SETTINGS.verticalTabsEnabled) return "horizontal";
    return TAB_SETTINGS.everythingInSidebar ? "sidebar" : "vertical";
};

function createKeepActiveSiteRow(site) {
    const row = document.createElement("div");

    const tile = document.createElement("span");
    tile.className = "letter-tile";
    tile.setAttribute("aria-hidden", "true");
    tile.textContent = site.charAt(0).toUpperCase();
    showSiteFavicon(tile, site);

    const name = document.createElement("span");
    name.className = "item-name";
    name.textContent = site;

    const remove = document.createElement("button");
    remove.className = "link-button";
    remove.textContent = "Entfernen";
    remove.setAttribute("aria-label", `${site} von der Liste „Immer aktiv lassen“ entfernen`);
    remove.addEventListener("click", () => {
        ladybird.sendMessage("setSiteKeptActive", { site, keepActive: false });
        keepActiveSiteStatus.textContent = `Tabs von ${site} können wieder entladen werden.`;
    });

    row.append(tile, name, remove);
    return row;
}

const renderKeepActiveSites = sites => {
    keepActiveSites.replaceChildren(...sites.map(createKeepActiveSiteRow));
    keepActiveSites.hidden = sites.length === 0;
};

// Accepts a host name as well as a whole address, such as one copied from the address bar, and returns its host name.
function siteFromInput(input) {
    const text = input.trim();
    if (text.length === 0) return null;
    try {
        const url = new URL(/^[a-z][a-z0-9+.-]*:\/\//i.test(text) ? text : `https://${text}`);
        if (url.protocol !== "http:" && url.protocol !== "https:") return null;
        return url.hostname.length > 0 ? url.hostname : null;
    } catch {
        return null;
    }
}

function addSiteToKeepActiveSites() {
    const site = siteFromInput(keepActiveSiteInput.value);
    if (!site) {
        keepActiveSiteStatus.textContent = "Das ist keine gültige Website. Gib etwa example.com ein.";
        return;
    }
    ladybird.sendMessage("setSiteKeptActive", { site, keepActive: true });
    keepActiveSiteInput.value = "";
    keepActiveSiteStatus.textContent = `Tabs von ${site} bleiben jetzt geladen.`;
}

addKeepActiveSite.addEventListener("click", addSiteToKeepActiveSites);
keepActiveSiteInput.addEventListener("keydown", event => {
    if (event.key === "Enter") {
        event.preventDefault();
        addSiteToKeepActiveSites();
    }
});
keepActiveSiteInput.addEventListener("input", () => {
    keepActiveSiteStatus.textContent = "";
});

const loadSettings = settings => {
    if (!Object.hasOwn(settings, "tabs")) {
        return;
    }

    TAB_SETTINGS = settings.tabs || {};

    const layout = tabLayout();
    for (const input of tabLayoutInputs) input.checked = input.value === layout;
    verticalTabsExpandOnHover.checked = !!TAB_SETTINGS.verticalTabsExpandOnHover;
    verticalTabsPosition.value = TAB_SETTINGS.verticalTabsPosition || "left";
    // NB: Settings from before the modes only hold the minutes, from which the browser chose the closest mode.
    memorySaverMode.value = TAB_SETTINGS.memorySaverMode || "balanced";
    tabProcesses.value = TAB_SETTINGS.tabProcesses || "perOrigin";
    renderKeepActiveSites(Array.isArray(TAB_SETTINGS.keepActiveSites) ? TAB_SETTINGS.keepActiveSites : []);
    updateVerticalTabsDependentSettings();
};

function saveTabSettings() {
    ladybird.sendMessage("setTabSettings", TAB_SETTINGS);
}

for (const input of tabLayoutInputs) {
    input.addEventListener("change", () => {
        if (!input.checked) return;
        TAB_SETTINGS.verticalTabsEnabled = input.value !== "horizontal";
        TAB_SETTINGS.everythingInSidebar = input.value === "sidebar";
        updateVerticalTabsDependentSettings();
        saveTabSettings();
    });
}

verticalTabsExpandOnHover.addEventListener("change", () => {
    TAB_SETTINGS.verticalTabsExpandOnHover = verticalTabsExpandOnHover.checked;
    saveTabSettings();
});

verticalTabsPosition.addEventListener("change", () => {
    TAB_SETTINGS.verticalTabsPosition = verticalTabsPosition.value;
    saveTabSettings();
});

memorySaverMode.addEventListener("change", () => {
    TAB_SETTINGS.memorySaverMode = memorySaverMode.value;
    delete TAB_SETTINGS.discardHiddenTabsAfterMinutes;
    saveTabSettings();
});

tabProcesses.addEventListener("change", () => {
    TAB_SETTINGS.tabProcesses = tabProcesses.value;
    saveTabSettings();
});

document.addEventListener("WebUIMessage", event => {
    if (event.detail.name === "loadFeatures") {
        loadFeatures(event.detail.data);
    } else if (event.detail.name === "loadSettings") {
        loadSettings(event.detail.data);
    }
});
