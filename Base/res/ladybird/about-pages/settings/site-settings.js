import { registerDialogDeepLink } from "./dialog-deep-link.js";

// The settings of one website, which the site information of the address bar opens: what the site keeps on this
// device, and the permissions that apply to it instead of the general ones.

const dialog = document.querySelector("#site-settings-dialog");
const closeButton = document.querySelector("#site-page-close");
const hostLabel = document.querySelector("#site-settings-host");
const usageLabel = document.querySelector("#site-settings-usage");
const deleteButton = document.querySelector("#site-settings-delete");
const permissionsList = document.querySelector("#site-settings-permissions");
const resetButton = document.querySelector("#site-settings-reset");
const clearOnExitRow = document.querySelector("#site-settings-clear-on-exit-row");
const clearOnExitSelect = document.querySelector("#site-settings-clear-on-exit");

const origin = new URLSearchParams(location.search).get("site");
let state = null;

const PERMISSIONS = {
    geolocation: "Standort",
    microphone: "Mikrofon",
    notifications: "Benachrichtigungen",
    camera: "Kamera",
};
const DECISIONS = { ask: "Fragen", allow: "Erlauben", block: "Blockieren" };
const AUTOPLAY = {
    ask: "Fragen",
    "allow-audio-and-video": "Erlauben",
    "block-audio": "Ton blockieren",
    "block-audio-and-video": "Blockieren",
};

const sizeFormatter = new Intl.NumberFormat("de-DE", { maximumFractionDigits: 1 });

function formatSize(bytes) {
    if (bytes < 1024) return `${bytes} Bytes`;
    if (bytes < 1024 * 1024) return `${sizeFormatter.format(bytes / 1024)} KB`;
    return `${sizeFormatter.format(bytes / 1024 / 1024)} MB`;
}

function addRow(setting, label, value, defaultLabel, options) {
    const row = document.createElement("div");
    row.className = "site-settings-row";
    row.classList.toggle("changed", value !== "default");
    const id = `site-setting-${setting}`;
    const text = document.createElement("label");
    text.htmlFor = id;
    text.textContent = label;
    const select = document.createElement("select");
    select.id = id;
    const defaultOption = new Option(`Standard (${defaultLabel})`, "default");
    select.add(defaultOption);
    for (const [optionValue, optionLabel] of Object.entries(options))
        select.add(new Option(optionLabel, optionValue));
    select.value = value;
    select.addEventListener("change", () => {
        ladybird.sendMessage("setSiteSetting", { origin, setting, value: select.value });
    });
    row.append(text, select);
    permissionsList.appendChild(row);
}

function render() {
    hostLabel.textContent = state.host;
    hostLabel.title = state.host;
    usageLabel.textContent =
        state.usage.size === 0 && state.usage.cookies === 0
            ? "Diese Website speichert keine Daten auf diesem Gerät."
            : `${formatSize(state.usage.size)} · ${state.usage.cookies} ${state.usage.cookies === 1 ? "Cookie" : "Cookies"}`;
    deleteButton.disabled = state.usage.sites.length === 0;

    // Whether the cookies and site data of this site go when the browser quits, as all sites or on their own.
    const clearDefault = state.clearOnExitDefault === "delete" ? "Löschen" : "Behalten";
    clearOnExitSelect.replaceChildren(
        new Option(`Standard (${clearDefault})`, "default"),
        new Option("Löschen", "delete"),
        new Option("Behalten", "keep")
    );
    clearOnExitSelect.value = state.clearOnExit ?? "default";
    clearOnExitRow.classList.toggle("changed", clearOnExitSelect.value !== "default");

    permissionsList.replaceChildren();
    for (const permission of state.permissions) {
        addRow(permission.name, PERMISSIONS[permission.name] ?? permission.name, permission.value, DECISIONS[permission.default], {
            allow: "Erlauben",
            block: "Blockieren",
        });
    }
    addRow("javascript", "JavaScript", state.javascript, "Erlauben", { allow: "Erlauben", block: "Blockieren" });
    addRow("cookies", "Cookies", state.cookies, "Erlauben", { allow: "Erlauben", block: "Blockieren" });
    addRow("popUps", "Pop-ups und Weiterleitungen", state.popUps, "Blockieren", { allow: "Erlauben", block: "Blockieren" });
    addRow("autoplay", "Automatische Wiedergabe", state.autoplay, AUTOPLAY[state.autoplayDefault], AUTOPLAY);
    addRow("forceDark", "Dunkelmodus erzwingen", state.forceDark, state.forceDarkDefault === "allow" ? "An" : "Aus", {
        allow: "An",
        block: "Aus",
    });
    if (state.blockingSite) {
        addRow("contentBlocking", "Werbung und Tracker blockieren", state.contentBlocking, "An", { block: "Aus" });
    }
    resetButton.disabled = !permissionsList.querySelector(".changed");
}

if (origin) {
    registerDialogDeepLink({
        hash: "site",
        tab: "privacy",
        dialog,
        onOpen: () => ladybird.sendMessage("loadSiteSettings", origin),
    });
}

closeButton.addEventListener("click", () => dialog.close());

clearOnExitSelect.addEventListener("change", () => {
    ladybird.sendMessage("setSiteSetting", { origin, setting: "clearOnExit", value: clearOnExitSelect.value });
});

deleteButton.addEventListener("click", () => {
    // Deleting the data cannot be undone, so the button asks once more.
    if (deleteButton.dataset.confirm !== "true") {
        deleteButton.dataset.confirm = "true";
        deleteButton.textContent = "Wirklich löschen?";
        setTimeout(() => {
            deleteButton.dataset.confirm = "false";
            deleteButton.textContent = "Daten löschen";
        }, 4000);
        return;
    }
    deleteButton.dataset.confirm = "false";
    deleteButton.textContent = "Daten löschen";
    ladybird.sendMessage("deleteSiteData", state.usage.sites);
    setTimeout(() => ladybird.sendMessage("loadSiteSettings", origin), 300);
});

resetButton.addEventListener("click", () => {
    ladybird.sendMessage("resetSiteSettings", origin);
});

document.addEventListener("WebUIMessage", event => {
    if (event.detail.name === "siteSettings" && dialog.open) {
        state = event.detail.data;
        render();
    }
});
