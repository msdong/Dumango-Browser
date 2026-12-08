import { registerDialogDeepLink } from "./dialog-deep-link.js";

const toggle = document.querySelector("#safe-browsing-toggle");
const reputationToggle = document.querySelector("#reputation-check-toggle");
// Lists older than this are shown as outdated: the browser updates them twice a day while it may.
const STALE_AFTER_MS = 3 * 24 * 60 * 60 * 1000;
const status = document.querySelector("#safe-browsing-status");
const updateButton = document.querySelector("#safe-browsing-update");
const progress = document.querySelector("#safe-browsing-progress");
const progressBar = document.querySelector("#safe-browsing-bar");
const progressStep = document.querySelector("#safe-browsing-step");
const progressFeeds = document.querySelector("#safe-browsing-feeds");
const progressSummary = document.querySelector("#safe-browsing-summary");
// The progress shows once the user asked for an update; the settings ask for news while lists load.
let updateRequested = false;
let pollTimer = null;
const reportedCount = document.querySelector("#reported-phishing-count");
const googleKey = document.querySelector("#google-safe-browsing-key");
const googleSave = document.querySelector("#google-safe-browsing-save");
const googleCancel = document.querySelector("#google-safe-browsing-cancel");
const googleState = document.querySelector("#google-safe-browsing-key-state");
const googleStored = document.querySelector("#google-safe-browsing-stored");
const googleEditor = document.querySelector("#google-safe-browsing-editor");
const googleChange = document.querySelector("#google-safe-browsing-change");
const googleRemove = document.querySelector("#google-safe-browsing-remove");
// Whether a key is stored, and whether the user is typing a new one in its place. The key itself never comes back.
let googleKeyStored = false;
let googleEditing = false;
let googleRejected = false;
const reportedSettings = document.querySelector("#reported-phishing-settings");
const reportedDialog = document.querySelector("#reported-phishing-dialog");
const reportedClose = document.querySelector("#reported-phishing-close");
const reportedList = document.querySelector("#reported-phishing-list");

const CHECK_ICON =
    '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M3 8.5l3.2 3.2L13 4.8" /></svg>';

const REMOVE_ICON =
    '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="2" aria-hidden="true"><path d="M3 3l10 10M13 3L3 13" /></svg>';

const dateFormatter = new Intl.DateTimeFormat("de-DE", { dateStyle: "medium", timeStyle: "short" });
const numberFormatter = new Intl.NumberFormat("de-DE");

const dayFormatter = new Intl.DateTimeFormat("de-DE", { dateStyle: "medium" });

function renderProgress(data) {
    const run = data.run ?? [];
    progress.hidden = !updateRequested || run.length === 0;
    clearTimeout(pollTimer);
    if (data.updating) pollTimer = setTimeout(() => ladybird.sendMessage("loadSafeBrowsing"), 400);
    if (progress.hidden) return;

    const finished = run.filter(feed => !["waiting", "loading"].includes(feed.state)).length;
    const loadingIndex = run.findIndex(feed => feed.state === "loading");
    const percent = Math.round((finished / run.length) * 100);
    progressBar.value = percent;
    progressStep.textContent = data.updating
        ? `Liste ${(loadingIndex >= 0 ? loadingIndex : finished) + 1} von ${run.length} · ${percent} %`
        : `${run.length} von ${run.length} · 100 %`;

    progressFeeds.replaceChildren();
    for (const feed of run) {
        const line = document.createElement("span");
        line.className = `feed ${feed.state}`;
        const entries = numberFormatter.format(feed.entries);
        const day = feed.updatedAt ? dayFormatter.format(new Date(feed.updatedAt)) : "";
        line.textContent = {
            waiting: `${feed.name}: wartet`,
            loading: `${feed.name}: wird geladen…`,
            updated: `${feed.name}: Fertig – ${entries} Einträge, Stand ${day}`,
            current: `${feed.name}: Bereits aktuell – ${entries} Einträge`,
            failed: `${feed.name}: Fehlgeschlagen – ${feed.error ?? "unbekannter Fehler"}`,
        }[feed.state];
        progressFeeds.appendChild(line);
    }

    progressSummary.hidden = data.updating;
    if (data.updating) return;
    const failed = run.filter(feed => feed.state === "failed");
    const updated = run.filter(feed => feed.state === "updated");
    progressSummary.className = "ct-result";
    progressSummary.replaceChildren();
    if (failed.length > 0) {
        progressSummary.classList.add("failure");
        const retry = document.createElement("button");
        retry.textContent = "Erneut versuchen";
        retry.addEventListener("click", requestUpdate);
        progressSummary.append(
            failed.length === run.length
                ? "Keine Liste ließ sich laden. Die bisherigen Listen bleiben aktiv. "
                : `${failed.length} von ${run.length} Listen ließen sich nicht laden; die übrigen sind aktuell. `,
            retry
        );
    } else if (updated.length > 0) {
        progressSummary.classList.add("success");
        progressSummary.textContent = `Fertig – alle ${run.length} Listen aktuell, ${numberFormatter.format(data.listed)} gefährliche Adressen`;
    } else {
        progressSummary.textContent = "Bereits aktuell – keine Liste hat sich geändert";
    }
}

// A stored key shows as a green mark with "Ändern" and "Entfernen"; the field to type one appears only when needed.
function renderGoogleKey(data) {
    if (data) {
        googleKeyStored = !!data.googleKeyStored;
        if (!googleKeyStored) googleEditing = false;
        googleState.dataset.kept = data.googleKeyKept ? "yes" : "no";
        googleState.dataset.enabled = data.enabled ? "yes" : "no";
    }
    const showEditor = !googleKeyStored || googleEditing;
    googleStored.hidden = showEditor;
    googleEditor.hidden = !showEditor;
    googleCancel.hidden = !(googleKeyStored && googleEditing);
    googleKey.placeholder = googleKeyStored ? "Neuer API-Schlüssel" : "API-Schlüssel";
    googleSave.disabled = !googleKey.value.trim();

    googleState.className = "ct-result";
    googleState.replaceChildren();
    if (googleRejected) {
        googleState.classList.add("failure");
        googleState.textContent = "Das ist kein gültiger API-Schlüssel. Erlaubt sind Buchstaben, Ziffern, „-“ und „_“.";
    } else if (googleKeyStored) {
        const kept = googleState.dataset.kept === "yes";
        const active = googleState.dataset.enabled === "yes";
        googleState.classList.add(kept ? "success" : "warning");
        googleState.innerHTML = CHECK_ICON;
        googleState.append(
            kept
                ? active
                    ? "Schlüssel gespeichert, verschlüsselt im Schlüsselbund des Systems"
                    : "Schlüssel gespeichert; wirkt, sobald der Schutz eingeschaltet ist"
                : "Schlüssel aktiv, aber nur bis zum Beenden: kein Schlüsselbund des Systems verfügbar"
        );
    }
    googleState.hidden = !googleRejected && !googleKeyStored;
}

function saveGoogleKey() {
    const key = googleKey.value.trim();
    if (!key) return;
    googleRejected = false;
    googleEditing = false;
    ladybird.sendMessage("setGoogleSafeBrowsingKey", key);
    googleKey.value = "";
    renderGoogleKey();
}

function requestUpdate() {
    updateRequested = true;
    updateButton.disabled = true;
    ladybird.sendMessage("updateSafeBrowsingLists");
}

function render(data) {
    toggle.checked = data.enabled;
    reputationToggle.checked = !!data.reputationCheck;
    reputationToggle.disabled = !data.enabled;
    status.classList.remove("warning");
    updateButton.disabled = !data.enabled || data.updating;
    updateButton.classList.toggle("checking", !!data.updating);
    updateButton.textContent = data.updating ? "Wird aktualisiert…" : "Jetzt aktualisieren";

    if (!data.enabled) {
        status.textContent = "Der Schutz ist ausgeschaltet.";
    } else if (data.updating) {
        status.textContent = "Die Listen werden aktualisiert…";
    } else if (data.listed > 0) {
        const count = data.listed === 1 ? "1 gefährliche Adresse" : `${numberFormatter.format(data.listed)} gefährliche Adressen`;
        status.textContent = data.lastUpdate
            ? `${count}, zuletzt aktualisiert am ${dateFormatter.format(new Date(data.lastUpdate))}`
            : count;
        if (data.oldestUpdate && Date.now() - data.oldestUpdate > STALE_AFTER_MS) {
            status.classList.add("warning");
            status.textContent += `. Achtung: Mindestens eine Liste ist veraltet (Stand ${dayFormatter.format(new Date(data.oldestUpdate))}). Bitte „Jetzt aktualisieren“ wählen oder die Internetverbindung prüfen.`;
        } else if (data.fromSnapshot) {
            status.textContent += " (mitgelieferter Stand, wird automatisch aktualisiert)";
        }
    } else {
        status.textContent = "Noch keine Listen geladen. Sie kommen automatisch, solange automatische Dienstverbindungen erlaubt sind, oder mit „Jetzt aktualisieren“.";
    }

    renderGoogleKey(data);

    const count = data.reportedHosts.length;
    reportedCount.textContent = count === 0 ? "Keine" : count === 1 ? "1 Website" : `${count} Websites`;

    renderProgress(data);

    reportedList.replaceChildren();
    for (const host of data.reportedHosts) {
        const item = document.createElement("div");
        item.className = "dialog-list-item";
        item.setAttribute("role", "listitem");
        item.dataset.host = host;

        const label = document.createElement("span");
        label.className = "dialog-list-item-label";
        label.textContent = host;

        const remove = document.createElement("button");
        remove.className = "dialog-button";
        remove.title = `Meldung von ${host} zurücknehmen`;
        remove.setAttribute("aria-label", remove.title);
        remove.innerHTML = REMOVE_ICON;
        remove.addEventListener("click", () => ladybird.sendMessage("forgetReportedPhishingHost", host));

        item.append(label, remove);
        reportedList.appendChild(item);
    }
    if (count === 0) {
        const placeholder = document.createElement("div");
        placeholder.className = "dialog-list-item-placeholder";
        placeholder.textContent = "Keine gemeldeten Websites";
        reportedList.appendChild(placeholder);
    }
}

registerDialogDeepLink({
    hash: "reportedPhishing",
    tab: "privacy",
    dialog: reportedDialog,
    onOpen: () => ladybird.sendMessage("loadSafeBrowsing"),
});

toggle.addEventListener("change", () => ladybird.sendMessage("setSafeBrowsingEnabled", toggle.checked));
reputationToggle.addEventListener("change", () => ladybird.sendMessage("setReputationCheckEnabled", reputationToggle.checked));
updateButton.addEventListener("click", requestUpdate);
// The key is sent once and never shown again; the field empties right away.
googleSave.addEventListener("click", saveGoogleKey);
googleKey.addEventListener("keydown", event => {
    if (event.key === "Enter") saveGoogleKey();
    else if (event.key === "Escape" && googleKeyStored) googleCancel.click();
});
googleKey.addEventListener("input", () => {
    googleRejected = false;
    renderGoogleKey();
});
googleChange.addEventListener("click", () => {
    googleEditing = true;
    renderGoogleKey();
    googleKey.focus();
});
googleCancel.addEventListener("click", () => {
    googleEditing = false;
    googleRejected = false;
    googleKey.value = "";
    renderGoogleKey();
});
googleRemove.addEventListener("click", () => {
    if (!confirm("API-Schlüssel für Google Safe Browsing entfernen? Seiten werden dann nur noch mit den Listen auf deinem Gerät geprüft.")) return;
    ladybird.sendMessage("setGoogleSafeBrowsingKey", "");
});
reportedSettings.addEventListener("click", () => {
    location.hash = "reportedPhishing";
});
reportedClose.addEventListener("click", () => reportedDialog.close());

document.addEventListener("WebUILoaded", () => ladybird.sendMessage("loadSafeBrowsing"));

document.addEventListener("WebUIMessage", event => {
    if (event.detail.name === "safeBrowsing") render(event.detail.data);
    if (event.detail.name === "googleSafeBrowsingKeyRejected") {
        googleRejected = true;
        googleEditing = googleKeyStored;
        renderGoogleKey();
    }
});

// Links to pages on the web open in a new tab, which the browser opens for the settings.
for (const link of document.querySelectorAll("a.external-link")) {
    link.addEventListener("click", event => {
        event.preventDefault();
        event.stopPropagation();
        ladybird.sendMessage("openLinkInNewTab", link.href);
    });
}

// The Certificate Transparency check: whether it runs, and the date of its log list, which comes from Google daily.
const certificateTransparencyStatus = document.querySelector("#certificate-transparency-status");
const certificateTransparencyResult = document.querySelector("#certificate-transparency-result");
const certificateTransparencyUpdate = document.querySelector("#certificate-transparency-update");
const certificateTransparencyDate = new Intl.DateTimeFormat("de-DE", { dateStyle: "medium" });

function fetchCertificateTransparencyList() {
    certificateTransparencyUpdate.disabled = true;
    certificateTransparencyUpdate.classList.add("checking");
    certificateTransparencyUpdate.textContent = "Wird geprüft…";
    certificateTransparencyResult.hidden = true;
    ladybird.sendMessage("updateCertificateTransparency");
}

function showCertificateTransparencyResult(result, day, reason) {
    certificateTransparencyResult.className = "ct-result";
    certificateTransparencyResult.replaceChildren();
    if (result === "updated") {
        certificateTransparencyResult.classList.add("success");
        certificateTransparencyResult.textContent = `Aktualisiert – Liste vom ${day}, Signatur geprüft`;
    } else if (result === "failed") {
        certificateTransparencyResult.classList.add("failure");
        const retry = document.createElement("button");
        retry.textContent = "Erneut versuchen";
        retry.addEventListener("click", fetchCertificateTransparencyList);
        certificateTransparencyResult.append(`Fehlgeschlagen: ${reason ?? "unbekannter Fehler"}. Die letzte gültige Liste bleibt aktiv.`, retry);
    } else {
        certificateTransparencyResult.textContent = `Bereits aktuell – Liste vom ${day}, Signatur geprüft`;
    }
    certificateTransparencyResult.hidden = false;
}

certificateTransparencyUpdate.addEventListener("click", fetchCertificateTransparencyList);

document.addEventListener("WebUILoaded", () => ladybird.sendMessage("loadCertificateTransparency"));
document.addEventListener("WebUIMessage", event => {
    if (event.detail.name !== "certificateTransparency")
        return;
    const { current, date, result, reason } = event.detail.data;
    certificateTransparencyUpdate.disabled = false;
    certificateTransparencyUpdate.classList.remove("checking");
    certificateTransparencyUpdate.textContent = "Jetzt aktualisieren";
    const day = date ? certificateTransparencyDate.format(new Date(date)) : null;
    certificateTransparencyStatus.classList.toggle("warning-text", !current);
    certificateTransparencyStatus.textContent = current
        ? `Aktiv: Zertifikate müssen in zwei bekannten Logs stehen. Log-Liste vom ${day}, täglich aktualisiert.`
        : `Pausiert: Die Log-Liste${day ? ` vom ${day}` : ""} ist älter als 70 Tage. Bis eine neue geladen ist, wird nicht gegen die Logs geprüft.`;
    if (result)
        showCertificateTransparencyResult(result, day, reason);
});
