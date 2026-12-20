/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

import { confirmDialog } from "./confirm-dialog.js";

const list = document.querySelector("#extensions-list");
const listTitle = document.querySelector("#extensions-list-title");
const webStoreLink = document.querySelector("#extension-web-store-link");
const webStoreHome = "https://chromewebstore.google.com/";
const empty = document.querySelector("#extensions-empty");
const installButton = document.querySelector("#extension-install-button");
const installFile = document.querySelector("#extension-install-file");
const confirmBox = document.querySelector("#extension-install-confirm");
const summary = document.querySelector("#extension-install-summary");
const accessList = document.querySelector("#extension-install-access");
const status = document.querySelector("#extension-install-status");
const acceptButton = document.querySelector("#extension-install-accept");
const replaceWarning = document.querySelector("#extension-install-replace-warning");
const unpackedButton = document.querySelector("#extension-unpacked-button");
const webStoreInput = document.querySelector("#extension-web-store-input");
const webStoreButton = document.querySelector("#extension-web-store-button");
const updatesRow = document.querySelector("#extension-updates-row");
const updatesStatus = document.querySelector("#extension-updates-status");
const updatesButton = document.querySelector("#extension-updates-button");

// The file waiting for the user's yes, as base64, or the id of the extension downloaded from the Chrome Web Store.
let pendingData = null;
let pendingStoreId = null;

function inspectWebStoreExtension(text) {
    resetInstall();
    status.textContent = "Erweiterung wird aus dem Chrome Web Store geladen und geprüft…";
    ladybird.sendMessage("inspectWebStoreExtension", text);
}

function toBase64(buffer) {
    const bytes = new Uint8Array(buffer);
    let binary = "";
    // NB: In chunks, as one call with millions of arguments overflows the stack.
    for (let offset = 0; offset < bytes.length; offset += 0x8000)
        binary += String.fromCharCode(...bytes.subarray(offset, offset + 0x8000));
    return btoa(binary);
}

function actionButton(text, label, onClick, title = "") {
    const button = document.createElement("button");
    button.className = "link-button";
    button.type = "button";
    button.textContent = text;
    button.setAttribute("aria-label", label);
    if (title) button.title = title;
    button.addEventListener("click", onClick);
    return button;
}

function sourceOf(extension) {
    if (extension.path) return { text: "Entpackt", kind: "folder" };
    if (extension.webStore) return { text: "Chrome Web Store", kind: "store" };
    return { text: extension.identity || "Datei", kind: "file" };
}

function createRow(extension) {
    const row = document.createElement("div");
    row.className = "extension-row";
    row.classList.toggle("is-disabled", !extension.enabled);

    const tile = document.createElement("span");
    tile.className = "extension-tile";
    tile.setAttribute("aria-hidden", "true");
    if (extension.icon) {
        const image = document.createElement("img");
        image.src = extension.icon;
        image.alt = "";
        image.width = 24;
        image.height = 24;
        tile.append(image);
    } else {
        tile.textContent = extension.name.charAt(0).toUpperCase();
    }

    const text = document.createElement("span");
    text.className = "item-name";
    const title = document.createElement("span");
    title.className = "extension-title";
    const name = document.createElement("strong");
    name.textContent = extension.name;
    const version = document.createElement("span");
    version.className = "extension-version";
    version.textContent = extension.version;
    title.append(name, version);
    const meta = document.createElement("span");
    meta.className = "extension-meta description";
    const source = sourceOf(extension);
    const pill = document.createElement("span");
    pill.className = `extension-pill extension-pill-${source.kind}`;
    pill.textContent = source.text;
    meta.append(pill);
    if (extension.description) {
        const description = document.createElement("span");
        description.className = "extension-description";
        description.textContent = extension.description;
        meta.append(description);
    }
    text.append(title, meta);
    text.title = [extension.description, extension.identity, extension.path, `Kennung: ${extension.id}`, ...extension.access].filter(Boolean).join("\n");

    const actions = document.createElement("span");
    actions.className = "extension-actions";
    if (extension.pendingUpdate) {
        // An update from the store that asks for more waits for the user, who sees what is new before agreeing.
        const update = actionButton(`Update auf ${extension.pendingUpdate} prüfen`, `Update von ${extension.name} prüfen`, () => inspectWebStoreExtension(extension.id), "Die neue Version verlangt mehr Rechte und wartet auf deine Zustimmung.");
        update.classList.add("extension-update");
        actions.append(update);
    }
    // An extension from a folder takes the folder's changes when it is loaded again, as in Chrome.
    if (extension.path) actions.append(actionButton("Neu laden", `${extension.name} neu laden`, () => ladybird.sendMessage("reloadExtension", extension.id), extension.path));
    // Optional rights the user granted on the extension's request, which they can take back at once.
    if (extension.granted?.length) actions.append(actionButton("Zusatzrechte entziehen", `Zusatzrechte von ${extension.name} entziehen`, () => ladybird.sendMessage("revokeExtensionGrants", extension.id), extension.granted.join("\n")));
    const remove = actionButton("Entfernen", `${extension.name} entfernen`, async () => {
        const confirmed = await confirmDialog({
            title: `„${extension.name}“ entfernen?`,
            text: extension.path ? "Die Erweiterung und ihre Daten werden entfernt. Der Ordner selbst bleibt erhalten." : "Die Erweiterung und ihre Daten werden entfernt.",
            action: "Entfernen",
        });
        if (confirmed) ladybird.sendMessage("uninstallExtension", extension.id);
    });
    remove.classList.add("extension-remove");
    actions.append(remove);

    const toggle = document.createElement("input");
    toggle.type = "checkbox";
    toggle.setAttribute("switch", "");
    toggle.checked = extension.enabled;
    toggle.setAttribute("aria-label", `${extension.name} aktivieren`);
    toggle.addEventListener("change", () => {
        row.classList.toggle("is-disabled", !toggle.checked);
        ladybird.sendMessage("setExtensionEnabled", { id: extension.id, enabled: toggle.checked });
    });

    row.append(tile, text, actions, toggle);
    return row;
}

function render(extensions) {
    const sorted = [...extensions].sort((a, b) => a.name.localeCompare(b.name, "de"));
    list.replaceChildren(...sorted.map(createRow));
    list.hidden = sorted.length === 0;
    listTitle.hidden = sorted.length === 0;
    empty.hidden = sorted.length !== 0;
    updatesRow.hidden = !sorted.some(extension => extension.webStore);
}

let pendingReplaces = false;

function resetInstall() {
    pendingData = null;
    pendingStoreId = null;
    pendingReplaces = false;
    acceptButton.textContent = "Installieren";
    replaceWarning.hidden = true;
    confirmBox.hidden = true;
    installFile.value = "";
}

installButton.addEventListener("click", () => installFile.click());

// NB: The field starts with the store's address; without the id of an extension in it, the store itself opens.
function addFromWebStore() {
    const text = webStoreInput.value.trim();
    if (/[a-p]{32}/.test(text)) inspectWebStoreExtension(text);
    else webStoreLink.click();
}
webStoreButton.addEventListener("click", addFromWebStore);
webStoreInput.addEventListener("keydown", event => {
    if (event.key === "Enter") addFromWebStore();
});

updatesButton.addEventListener("click", () => {
    updatesButton.disabled = true;
    updatesStatus.textContent = "Suche nach Updates…";
    ladybird.sendMessage("checkExtensionUpdates");
});

unpackedButton.addEventListener("click", () => {
    status.textContent = "";
    ladybird.sendMessage("loadUnpackedExtension");
});

installFile.addEventListener("change", async () => {
    const file = installFile.files[0];
    if (!file) return;
    if (file.size > 32 * 1024 * 1024) {
        status.textContent = "Die Datei ist zu groß.";
        resetInstall();
        return;
    }
    status.textContent = "Erweiterung wird geprüft…";
    pendingData = toBase64(await file.arrayBuffer());
    ladybird.sendMessage("inspectExtension", { data: pendingData });
});

acceptButton.addEventListener("click", () => {
    if (!pendingData && !pendingStoreId) return;
    status.textContent = pendingReplaces ? "Erweiterung wird ersetzt…" : "Erweiterung wird installiert…";
    if (pendingStoreId) ladybird.sendMessage("installWebStoreExtension", { id: pendingStoreId, replace: pendingReplaces });
    else ladybird.sendMessage("installExtension", { data: pendingData, replace: pendingReplaces });
    resetInstall();
    webStoreInput.value = webStoreHome;
});

document.querySelector("#extension-install-cancel").addEventListener("click", () => {
    status.textContent = "";
    resetInstall();
});

document.addEventListener("WebUIMessage", event => {
    const { name, data } = event.detail;
    if (name === "extensions") {
        render(data ?? []);
    } else if (name === "extensionInspected") {
        if (data.error) {
            status.textContent = data.error;
            resetInstall();
            return;
        }
        status.textContent = "";
        pendingStoreId = data.storeId ?? null;
        pendingReplaces = !!data.replaces;
        if (pendingReplaces) {
            // An archive with the same name takes the installed extension's place and its data, so the user sees which.
            summary.textContent = data.webStore
                ? `„${data.name}“ ${data.version} aus dem Chrome Web Store ersetzt die installierte Version ${data.replaces.version} und übernimmt ihre Daten. Die neue Version darf:`
                : `„${data.name}“ ${data.version} ersetzt die installierte Erweiterung „${data.replaces.name}“ ${data.replaces.version} und übernimmt ihre Daten. Ersetze sie nur, wenn die Datei vom selben Anbieter stammt. Die neue Version darf:`;
            const added = data.access.filter(text => !data.replaces.access.includes(text));
            replaceWarning.textContent = added.length
                ? `Neu gegenüber der installierten Version: ${added.join(", ")}.`
                : "Die neue Version verlangt keine weiteren Rechte.";
            replaceWarning.hidden = false;
            acceptButton.textContent = "Ersetzen";
        } else {
            const origin = data.webStore ? " Die Datei ist vom Chrome Web Store signiert." : data.signed ? "" : " Die Datei ist nicht signiert.";
            summary.textContent = `„${data.name}“ ${data.version} installieren?${origin} Diese Erweiterung darf:`;
        }
        const access = data.access.length ? data.access : ["Nichts über ihre eigenen Seiten hinaus"];
        accessList.replaceChildren(...access.map(text => Object.assign(document.createElement("li"), { textContent: text })));
        confirmBox.hidden = false;
    } else if (name === "extensionInstalled") {
        status.textContent = data.error ?? (data.reloaded ? "Die Erweiterung wurde neu geladen." : "Die Erweiterung ist installiert.");
    } else if (name === "extensionUpdatesChecked") {
        updatesButton.disabled = false;
        if (data.error) updatesStatus.textContent = data.error;
        else if (data.updated === 1) updatesStatus.textContent = "Eine Erweiterung wurde aktualisiert.";
        else if (data.updated > 1) updatesStatus.textContent = `${data.updated} Erweiterungen wurden aktualisiert.`;
        else updatesStatus.textContent = "Alle Erweiterungen sind aktuell.";
    }
});

function revealIfLinked() {
    if (location.hash === "#extensions") list.closest(".card")?.previousElementSibling?.scrollIntoView({ block: "start" });
}

window.addEventListener("hashchange", revealIfLinked);

document.addEventListener("WebUILoaded", () => {
    ladybird.sendMessage("loadExtensions");
    revealIfLinked();
    // NB: The bar on a store page opens the settings with the extension's id, which starts the check right away.
    const storeId = location.hash.match(/^#webstore=([a-p]{32})$/)?.[1];
    if (storeId) {
        webStoreInput.value = storeId;
        inspectWebStoreExtension(storeId);
        // NB: A restored or reloaded tab must not offer the installation again.
        history.replaceState(null, "", "#extensions");
        revealIfLinked();
    }
});
