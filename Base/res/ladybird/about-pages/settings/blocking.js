import { showSiteFavicon } from "./site-favicons.js";

const contentBlockerLists = document.querySelector("#content-blocker-lists");
const languageLists = document.querySelector("#language-content-blocker-lists");
const updateLists = document.querySelector("#update-content-blocker-lists");
const addFilterList = document.querySelector("#add-filter-list");
const addFilterListForm = document.querySelector("#add-filter-list-form");
const subscriptionUrl = document.querySelector("#custom-content-blocker-subscription-url");
const addSubscription = document.querySelector("#add-content-blocker-subscription");
const subscriptionStatus = document.querySelector("#custom-content-blocker-subscription-status");
const localListPicker = document.querySelector("#local-content-blocker-list-picker");
const importLocalList = document.querySelector("#import-local-content-blocker-list");
const localListStatus = document.querySelector("#local-content-blocker-list-status");
const disabledSites = document.querySelector("#content-blocker-disabled-sites");
const disabledSiteInput = document.querySelector("#content-blocker-disabled-site-input");
const addDisabledSite = document.querySelector("#add-content-blocker-disabled-site");
const disabledSiteStatus = document.querySelector("#content-blocker-disabled-site-status");
const customFilters = document.querySelector("#custom-content-blocker-filters");
const saveCustomFilters = document.querySelector("#save-custom-content-blocker-filters");
const customFiltersStatus = document.querySelector("#custom-content-blocker-filters-status");
const enableContentBlocking = document.querySelector("#enable-content-blocking");
const rejectCookieBanners = document.querySelector("#reject-cookie-banners");
const hiddenElements = document.querySelector("#hidden-elements");
const hiddenElementsEmpty = document.querySelector("#hidden-elements-empty");

const maximumCustomFilterSize = 4 * 1024 * 1024;

let updateTimer;
// The progress shows once the user asked for an update.
let updateRequested = false;
const progress = document.querySelector("#content-blocker-progress");
const progressBar = document.querySelector("#content-blocker-bar");
const progressStep = document.querySelector("#content-blocker-step");
const progressLists = document.querySelector("#content-blocker-feeds");
const progressSummary = document.querySelector("#content-blocker-summary");
const ruleFormatter = new Intl.NumberFormat("de-DE");
const dayFormatter = new Intl.DateTimeFormat("de-DE", { dateStyle: "medium" });

function requestListUpdate() {
    updateRequested = true;
    ladybird.sendMessage("updateContentBlockerLists");
}

function renderProgress(run, updating) {
    progress.hidden = !updateRequested || run.length === 0;
    if (progress.hidden) return;
    const finished = run.filter(list => !["waiting", "loading"].includes(list.state)).length;
    const loadingIndex = run.findIndex(list => list.state === "loading");
    const percent = Math.round((finished / run.length) * 100);
    progressBar.value = percent;
    progressStep.textContent = updating
        ? `Liste ${(loadingIndex >= 0 ? loadingIndex : finished) + 1} von ${run.length} · ${percent} %`
        : `${run.length} von ${run.length} · 100 %`;
    progressLists.replaceChildren();
    for (const list of run) {
        const line = document.createElement("span");
        line.className = `feed ${list.state}`;
        const rules = ruleFormatter.format(list.rules);
        const day = list.updatedAt ? dayFormatter.format(new Date(list.updatedAt)) : "";
        line.textContent = {
            waiting: `${list.name}: wartet`,
            loading: `${list.name}: wird geladen…`,
            updated: `${list.name}: Fertig – ${rules} Regeln, Stand ${day}`,
            current: `${list.name}: Bereits aktuell – ${rules} Regeln`,
            failed: `${list.name}: Fehlgeschlagen – ${list.error ?? "unbekannter Fehler"}`,
        }[list.state];
        progressLists.appendChild(line);
    }
    progressSummary.hidden = updating;
    if (updating) return;
    const failed = run.filter(list => list.state === "failed");
    progressSummary.className = "ct-result";
    progressSummary.replaceChildren();
    if (failed.length > 0) {
        progressSummary.classList.add("failure");
        const retry = document.createElement("button");
        retry.textContent = "Erneut versuchen";
        retry.addEventListener("click", requestListUpdate);
        progressSummary.append(
            failed.length === run.length
                ? "Keine Liste ließ sich laden. Die bisherigen Listen bleiben aktiv. "
                : `${failed.length} von ${run.length} Listen ließen sich nicht laden; die übrigen sind aktuell. `,
            retry
        );
    } else if (run.some(list => list.state === "updated")) {
        progressSummary.classList.add("success");
        progressSummary.textContent = `Fertig – alle ${run.length} Listen aktuell`;
    } else {
        progressSummary.textContent = "Bereits aktuell – keine Liste hat sich geändert";
    }
}
let savedCustomFilters = "";

function createListRow(list, removable = false) {
    const row = document.querySelector("#filter-list-row").content.firstElementChild.cloneNode(true);
    const toggle = row.querySelector("input");
    const label = row.querySelector("label");
    const labelText = row.querySelector(".label");
    const details = row.querySelector(".description");

    const id = `content-blocker-list-${list.identifier}`;
    const name = list.name ?? list.url;

    toggle.id = id;
    label.htmlFor = id;
    labelText.textContent = name;

    // A list added by the user has no description of its own, so it is described by where it comes from.
    details.textContent = list.description || (list.url ? new URL(list.url).host : "Lokale Datei");

    toggle.checked = list.enabled;
    toggle.addEventListener("change", () => {
        ladybird.sendMessage("setContentBlockerListEnabled", { identifier: list.identifier, enabled: toggle.checked });
    });

    const remove = row.querySelector("button");
    if (removable) {
        remove.setAttribute("aria-label", `${name} entfernen`);
        remove.addEventListener("click", () => ladybird.sendMessage("removeContentBlockerList", list.identifier));
    } else {
        remove.remove();
    }

    return row;
}

function createDisabledSiteRow(site) {
    const row = document.createElement("div");

    const tile = document.createElement("span");
    tile.className = "letter-tile";
    tile.setAttribute("aria-hidden", "true");
    tile.textContent = site.charAt(0).toUpperCase();
    showSiteFavicon(tile, site);

    const name = document.createElement("span");
    name.className = "item-name";
    name.textContent = site;

    const turnBackOn = document.createElement("button");
    turnBackOn.className = "link-button";
    turnBackOn.textContent = "Wieder einschalten";
    turnBackOn.setAttribute("aria-label", `Inhaltsblockierung für ${site} wieder einschalten`);
    turnBackOn.addEventListener("click", () => {
        ladybird.sendMessage("setContentBlockerEnabledForSite", { site, enabled: true });
    });

    row.append(tile, name, turnBackOn);
    return row;
}

// The rules "Element blockieren" writes, such as "example.com##div.ad", by the sites they are for. Rules for every site,
// exceptions, scriptlets and HTML filters are left to the own filters below.
const isScrollUnlockRule = rule => /##(html|body):style\(/.test(rule);

function elementHidingRulesBySite(filters) {
    const sites = new Map();
    for (const line of filters.split("\n")) {
        const rule = line.trim();
        if (rule.startsWith("!") || rule.startsWith("[")) continue;
        const separator = rule.indexOf("##");
        if (separator <= 0) continue;
        const domains = rule.slice(0, separator);
        const selector = rule.slice(separator + 2);
        if (!selector || selector.startsWith("+") || selector.startsWith("^") || /[#/ ]/.test(domains)) continue;
        const site = domains.split(",").find(domain => domain && !domain.startsWith("~"));
        if (!site) continue;
        if (!sites.has(site)) sites.set(site, []);
        if (!sites.get(site).includes(rule)) sites.get(site).push(rule);
    }
    return sites;
}

function createHiddenElementRuleRow(rule, siteRules) {
    const row = document.createElement("div");
    row.className = "hidden-element-rule";
    const selector = rule.slice(rule.indexOf("##") + 2);
    const unlocksScroll = isScrollUnlockRule(rule);

    const text = document.createElement(unlocksScroll ? "span" : "code");
    text.className = unlocksScroll ? "item-name description" : "";
    text.textContent = unlocksScroll ? "Bildlauf wieder erlaubt" : selector;
    text.title = rule;

    const show = document.createElement("button");
    show.className = "link-button";
    show.textContent = unlocksScroll ? "Entfernen" : "Anzeigen";
    show.setAttribute("aria-label", unlocksScroll ? "Regel für den Bildlauf entfernen" : `Element ${selector} wieder anzeigen`);
    show.addEventListener("click", () => {
        // A rule that lets the page scroll again goes once no hidden layer is left for it.
        const remaining = siteRules.filter(other => other !== rule);
        const rules = remaining.every(isScrollUnlockRule) ? [rule, ...remaining] : [rule];
        ladybird.sendMessage("removeCustomContentBlockerFilters", rules);
    });

    row.append(text, show);
    return row;
}

function renderHiddenElements(filters) {
    const sites = [...elementHidingRulesBySite(filters)].sort(([a], [b]) => a.localeCompare(b));
    const rows = [];
    for (const [site, rules] of sites) {
        const row = document.createElement("div");

        const tile = document.createElement("span");
        tile.className = "letter-tile";
        tile.setAttribute("aria-hidden", "true");
        tile.textContent = site.charAt(0).toUpperCase();
        showSiteFavicon(tile, site);

        const name = document.createElement("span");
        name.className = "item-name";
        name.textContent = site;
        const elements = rules.filter(rule => !isScrollUnlockRule(rule)).length || 1;
        const count = document.createElement("span");
        count.className = "description";
        count.textContent = elements === 1 ? "1 Element" : `${elements} Elemente`;
        name.append(count);

        const showAll = document.createElement("button");
        showAll.className = "link-button";
        showAll.textContent = "Alle anzeigen";
        showAll.setAttribute("aria-label", `Alle ausgeblendeten Elemente auf ${site} wieder anzeigen`);
        showAll.addEventListener("click", () => ladybird.sendMessage("removeCustomContentBlockerFilters", rules));

        row.append(tile, name, showAll);
        rows.push(row, ...rules.map(rule => createHiddenElementRuleRow(rule, rules)));
    }
    hiddenElements.replaceChildren(...rows);
    hiddenElements.hidden = rows.length === 0;
    hiddenElementsEmpty.hidden = rows.length !== 0;
}

function loadSettings(settings) {
    if (Object.hasOwn(settings, "contentBlockers")) {
        const contentBlockers = settings.contentBlockers;
        enableContentBlocking.checked = contentBlockers.enabled;
        rejectCookieBanners.checked = contentBlockers.rejectCookieBanners !== false;

        if (customFilters.value === savedCustomFilters) {
            customFilters.value = contentBlockers.customFilters;
        }

        savedCustomFilters = contentBlockers.customFilters;
        renderHiddenElements(contentBlockers.customFilters);

        const sites = [...(contentBlockers.disabledSites ?? [])].sort();
        disabledSites.replaceChildren(...sites.map(createDisabledSiteRow));
        disabledSites.hidden = sites.length === 0;
    }

    if (Object.hasOwn(settings, "contentBlockerLists")) {
        contentBlockerLists.replaceChildren();
        languageLists.replaceChildren();

        for (const list of settings.contentBlockerLists) {
            const container = list.builtIn && list.languageSpecific ? languageLists : contentBlockerLists;
            container.append(createListRow(list, !list.builtIn));
        }
    }

    if (Object.hasOwn(settings, "contentBlockerListUpdateInProgress")) {
        updateLists.disabled = settings.contentBlockerListUpdateInProgress;
        updateLists.innerText = settings.contentBlockerListUpdateInProgress ? "Wird aktualisiert…" : "Aktivierte Listen aktualisieren";
        renderProgress(settings.contentBlockerUpdateRun ?? [], settings.contentBlockerListUpdateInProgress);

        clearInterval(updateTimer);
        if (settings.contentBlockerListUpdateInProgress) {
            updateTimer = setInterval(() => ladybird.sendMessage("refreshSettings"), 1000);
        }
    }
}

addFilterList.addEventListener("click", () => {
    addFilterListForm.hidden = !addFilterListForm.hidden;
    addFilterList.setAttribute("aria-expanded", String(!addFilterListForm.hidden));
    if (!addFilterListForm.hidden) subscriptionUrl.focus();
});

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

function addSiteToDisabledSites() {
    const site = siteFromInput(disabledSiteInput.value);
    if (!site) {
        disabledSiteStatus.textContent = "Das ist keine gültige Website. Gib etwa example.com ein.";
        return;
    }
    ladybird.sendMessage("setContentBlockerEnabledForSite", { site, enabled: false });
    disabledSiteInput.value = "";
    disabledSiteStatus.textContent = `Auf ${site} wird nichts mehr blockiert.`;
}

addDisabledSite.addEventListener("click", addSiteToDisabledSites);
disabledSiteInput.addEventListener("keydown", event => {
    if (event.key === "Enter") {
        event.preventDefault();
        addSiteToDisabledSites();
    }
});
disabledSiteInput.addEventListener("input", () => {
    disabledSiteStatus.textContent = "";
});

rejectCookieBanners.addEventListener("change", () => {
    ladybird.sendMessage("setRejectCookieBanners", rejectCookieBanners.checked);
});

enableContentBlocking.addEventListener("change", () => {
    ladybird.sendMessage("setContentBlockerEnabled", enableContentBlocking.checked);
});

addSubscription.addEventListener("click", () => {
    subscriptionUrl.value = ensureURLHasScheme(subscriptionUrl.value);
    if (!subscriptionUrl.reportValidity() || subscriptionUrl.value.length === 0) {
        return;
    }
    const url = new URL(subscriptionUrl.value);
    if (url.protocol !== "http:" && url.protocol !== "https:") {
        subscriptionStatus.innerText = "Gib eine HTTP- oder HTTPS-URL ein.";
        return;
    }
    ladybird.sendMessage("addCustomContentBlockerSubscription", subscriptionUrl.value);
    subscriptionUrl.value = "";
});

updateLists.addEventListener("click", () => {
    requestListUpdate();
});

importLocalList.addEventListener("click", () => localListPicker.click());
localListPicker.addEventListener("change", async () => {
    const file = localListPicker.files[0];
    if (!file) {
        return;
    }
    if (file.size > 64 * 1024 * 1024) {
        localListStatus.innerText = "Die ausgewählte Liste ist größer als 64 MiB.";
        localListPicker.value = "";
        return;
    }
    const data = {
        name: file.name,
        contents: await file.text(),
    };
    // IPC's JSON serializer uses six-byte escapes for carriage returns and form feeds.
    const serialized = JSON.stringify(data, (_, value) =>
        typeof value === "string" ? value.replace(/[\r\f]/g, "\0") : value
    );
    // Leave room for the IPC message headers and method name.
    const maximumPayloadSize = 64 * 1024 * 1024 - 1024;
    if (
        serialized.length > maximumPayloadSize ||
        new TextEncoder().encode(serialized).byteLength > maximumPayloadSize
    ) {
        localListStatus.innerText = "Die kodierte Liste ist zu groß zum Importieren.";
        localListPicker.value = "";
        return;
    }
    ladybird.sendMessage("importLocalContentBlockerList", data);
    localListPicker.value = "";
});

saveCustomFilters.addEventListener("click", () => {
    if (new TextEncoder().encode(customFilters.value).byteLength > maximumCustomFilterSize) {
        customFiltersStatus.innerText = "Eigene Filter dürfen höchstens 4 MiB groß sein.";
        customFilters.focus();
        return;
    }
    ladybird.sendMessage("setCustomContentBlockerFilters", customFilters.value);
    customFiltersStatus.innerText = "Gespeichert";
});

document.addEventListener("WebUIMessage", event => {
    if (event.detail.name === "loadSettings") {
        loadSettings(event.detail.data);
    } else if (event.detail.name === "contentBlockerResult") {
        const result = event.detail.data;
        const status = result.operation === "subscription" ? subscriptionStatus : localListStatus;
        status.innerText = result.message;
    }
});
