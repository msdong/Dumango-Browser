/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

const list = document.querySelector("#extensions-list");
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

// The file waiting for the user's yes, as base64.
let pendingData = null;

function toBase64(buffer) {
    const bytes = new Uint8Array(buffer);
    let binary = "";
    // NB: In chunks, as one call with millions of arguments overflows the stack.
    for (let offset = 0; offset < bytes.length; offset += 0x8000)
        binary += String.fromCharCode(...bytes.subarray(offset, offset + 0x8000));
    return btoa(binary);
}

function createRow(extension) {
    const row = document.createElement("div");

    const tile = document.createElement("span");
    tile.className = "letter-tile";
    tile.setAttribute("aria-hidden", "true");
    if (extension.icon) {
        const image = document.createElement("img");
        image.src = extension.icon;
        image.alt = "";
        image.width = 20;
        image.height = 20;
        tile.append(image);
    } else {
        tile.textContent = extension.name.charAt(0).toUpperCase();
    }

    const name = document.createElement("span");
    name.className = "item-name";
    name.textContent = `${extension.name} ${extension.version}`;
    name.title = [extension.description, extension.identity, extension.path, `Kennung: ${extension.id}`, ...extension.access]
        .filter(Boolean)
        .join("\n");

    const toggle = document.createElement("input");
    toggle.type = "checkbox";
    toggle.setAttribute("switch", "");
    toggle.checked = extension.enabled;
    toggle.setAttribute("aria-label", `${extension.name} aktivieren`);
    toggle.addEventListener("change", () => ladybird.sendMessage("setExtensionEnabled", { id: extension.id, enabled: toggle.checked }));

    const remove = document.createElement("button");
    remove.className = "link-button";
    remove.textContent = "Entfernen";
    remove.setAttribute("aria-label", `${extension.name} entfernen`);
    remove.addEventListener("click", () => {
        const question = extension.path
            ? `„${extension.name}“ und ihre Daten entfernen? Der Ordner selbst bleibt erhalten.`
            : `„${extension.name}“ mit ihren Daten entfernen?`;
        if (confirm(question)) ladybird.sendMessage("uninstallExtension", extension.id);
    });

    row.append(tile, name, toggle);
    if (extension.path) {
        // An extension from a folder takes the folder's changes when it is loaded again, as in Chrome.
        const reload = document.createElement("button");
        reload.className = "link-button";
        reload.textContent = "Neu laden";
        reload.title = extension.path;
        reload.setAttribute("aria-label", `${extension.name} neu laden`);
        reload.addEventListener("click", () => ladybird.sendMessage("reloadExtension", extension.id));
        row.append(reload);
    }
    if (extension.granted?.length) {
        // Optional rights the user granted on the extension's request, which they can take back at once.
        const revoke = document.createElement("button");
        revoke.className = "link-button";
        revoke.textContent = "Zusatzrechte entziehen";
        revoke.title = extension.granted.join("\n");
        revoke.setAttribute("aria-label", `Zusatzrechte von ${extension.name} entziehen`);
        revoke.addEventListener("click", () => ladybird.sendMessage("revokeExtensionGrants", extension.id));
        row.append(revoke);
    }
    row.append(remove);
    return row;
}

function render(extensions) {
    const sorted = [...extensions].sort((a, b) => a.name.localeCompare(b.name, "de"));
    list.replaceChildren(...sorted.map(createRow));
    list.hidden = sorted.length === 0;
    empty.hidden = sorted.length !== 0;
}

let pendingReplaces = false;

function resetInstall() {
    pendingData = null;
    pendingReplaces = false;
    acceptButton.textContent = "Installieren";
    replaceWarning.hidden = true;
    confirmBox.hidden = true;
    installFile.value = "";
}

installButton.addEventListener("click", () => installFile.click());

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
    if (!pendingData) return;
    status.textContent = pendingReplaces ? "Erweiterung wird ersetzt…" : "Erweiterung wird installiert…";
    ladybird.sendMessage("installExtension", { data: pendingData, replace: pendingReplaces });
    resetInstall();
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
        pendingReplaces = !!data.replaces;
        if (pendingReplaces) {
            // An archive with the same name takes the installed extension's place and its data, so the user sees which.
            summary.textContent = `„${data.name}“ ${data.version} ersetzt die installierte Erweiterung „${data.replaces.name}“ ${data.replaces.version} und übernimmt ihre Daten. Ersetze sie nur, wenn die Datei vom selben Anbieter stammt. Die neue Version darf:`;
            const added = data.access.filter(text => !data.replaces.access.includes(text));
            replaceWarning.textContent = added.length
                ? `Neu gegenüber der installierten Version: ${added.join(", ")}.`
                : "Die neue Version verlangt keine weiteren Rechte.";
            replaceWarning.hidden = false;
            acceptButton.textContent = "Ersetzen";
        } else {
            summary.textContent = `„${data.name}“ ${data.version} installieren?${data.signed ? "" : " Die Datei ist nicht signiert."} Diese Erweiterung darf:`;
        }
        const access = data.access.length ? data.access : ["Nichts über ihre eigenen Seiten hinaus"];
        accessList.replaceChildren(...access.map(text => Object.assign(document.createElement("li"), { textContent: text })));
        confirmBox.hidden = false;
    } else if (name === "extensionInstalled") {
        status.textContent = data.error ?? (data.reloaded ? "Die Erweiterung wurde neu geladen." : "Die Erweiterung ist installiert.");
    }
});

function revealIfLinked() {
    if (location.hash === "#extensions") list.closest(".card")?.previousElementSibling?.scrollIntoView({ block: "start" });
}

window.addEventListener("hashchange", revealIfLinked);

document.addEventListener("WebUILoaded", () => {
    ladybird.sendMessage("loadExtensions");
    revealIfLinked();
});
