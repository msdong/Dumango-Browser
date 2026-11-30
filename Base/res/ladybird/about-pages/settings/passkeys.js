import { showSiteFavicon } from "./site-favicons.js";

const passkeysList = document.querySelector("#passkeys-list");
const passkeysCount = document.querySelector("#passkeys-count");
const passkeysProtection = document.querySelector("#passkeys-protection");

const REMOVE_ICON =
    '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="2" aria-hidden="true"><path d="M3 3l10 10M13 3L3 13" /></svg>';

const EDIT_ICON =
    '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M10.5 2.5l3 3L6 13H3v-3z" /><path d="M9 4l3 3" /></svg>';

let renaming = null;

// NB: The same tiles as the passwords', tinted by the site's name.
function siteTile(site) {
    const tile = document.createElement("span");
    tile.className = "site-tile";
    tile.setAttribute("aria-hidden", "true");
    const host = site.replace(/^www\./, "");
    tile.textContent = (host.match(/[\p{L}\p{N}]/u) ?? ["?"])[0];
    let hash = 0;
    for (const character of host) hash = (hash * 31 + character.codePointAt(0)) >>> 0;
    tile.style.setProperty("--tile-hue", String(hash % 360));
    showSiteFavicon(tile, site);
    return tile;
}

const dateFormatter = new Intl.DateTimeFormat("de-DE", { dateStyle: "medium" });

let lastData = null;

function renderPasskeys(data) {
    lastData = data;
    passkeysList.replaceChildren();
    passkeysCount.textContent = data.passkeys.length ? `${data.passkeys.length}` : "";

    passkeysProtection.textContent = {
        keystore: "Die Passkeys sind verschlüsselt gespeichert; ihr Schlüssel liegt im Schlüsselbund deines Systems.",
        master: "Die Passkeys sind verschlüsselt gespeichert und mit deinem Master-Passwort geschützt.",
        memory: "Die Passkeys dieses Profils gibt es nur, solange der Browser läuft.",
    }[data.protection] ?? "Die Passkeys sind verschlüsselt gespeichert; ihr Schlüssel liegt in einer Datei, die nur du lesen kannst.";

    if (data.passkeys.length === 0) {
        const placeholder = document.createElement("div");
        placeholder.className = "dialog-list-item-placeholder";
        placeholder.textContent = "Noch keine Passkeys. Websites, die Passkeys anbieten, fragen beim Registrieren nach.";
        passkeysList.appendChild(placeholder);
        return;
    }

    const passkeys = [...data.passkeys].sort((a, b) => a.site.localeCompare(b.site));
    for (const passkey of passkeys) {
        const item = document.createElement("div");
        item.className = "dialog-list-item";
        item.setAttribute("role", "listitem");
        item.dataset.id = passkey.id;

        const label = document.createElement("div");
        label.className = "dialog-list-item-label";
        label.textContent = passkey.site;

        const account = passkey.displayName && passkey.displayName !== passkey.userName
            ? `${passkey.displayName} (${passkey.userName})`
            : passkey.userName;
        const description = document.createElement("p");
        description.className = "description";
        const used = passkey.lastUsedAt
            ? `zuletzt benutzt am ${dateFormatter.format(new Date(passkey.lastUsedAt))}`
            : "noch nicht benutzt";
        const accountLine = document.createElement("p");
        accountLine.className = "description password-account";
        accountLine.textContent = account;
        label.appendChild(accountLine);
        description.classList.add("password-meta");
        description.textContent = `erstellt am ${dateFormatter.format(new Date(passkey.createdAt))} · ${used}`;
        label.appendChild(description);

        if (renaming === passkey.id) {
            const form = document.createElement("form");
            form.className = "passkey-edit";
            const name = document.createElement("input");
            name.type = "text";
            name.value = passkey.displayName || passkey.userName;
            name.setAttribute("aria-label", `Name des Passkeys für ${passkey.site}`);
            const save = document.createElement("button");
            save.type = "submit";
            save.className = "primary-button";
            save.textContent = "Speichern";
            const cancel = document.createElement("button");
            cancel.type = "button";
            cancel.className = "secondary-button";
            cancel.textContent = "Abbrechen";
            cancel.addEventListener("click", () => {
                renaming = null;
                ladybird.sendMessage("loadPasskeys");
            });
            form.addEventListener("submit", event => {
                event.preventDefault();
                renaming = null;
                ladybird.sendMessage("renamePasskey", { id: passkey.id, name: name.value });
            });
            form.append(name, save, cancel);
            item.append(form);
            passkeysList.appendChild(item);
            setTimeout(() => name.focus(), 0);
            continue;
        }

        const rename = document.createElement("button");
        rename.className = "dialog-button";
        rename.title = `Passkey für ${passkey.site} umbenennen`;
        rename.setAttribute("aria-label", rename.title);
        rename.innerHTML = EDIT_ICON;
        rename.addEventListener("click", () => {
            renaming = passkey.id;
            renderPasskeys(lastData);
        });

        const remove = document.createElement("button");
        remove.className = "dialog-button";
        remove.title = `Passkey für ${passkey.site} löschen`;
        remove.setAttribute("aria-label", remove.title);
        remove.innerHTML = REMOVE_ICON;
        // Deleting a passkey cannot be undone, so the button asks once more.
        remove.addEventListener("click", () => {
            if (remove.dataset.confirm !== "true") {
                remove.dataset.confirm = "true";
                remove.title = "Zum Löschen erneut klicken";
                remove.setAttribute("aria-label", `Passkey für ${passkey.site} endgültig löschen`);
                setTimeout(() => {
                    remove.dataset.confirm = "false";
                    remove.title = `Passkey für ${passkey.site} löschen`;
                }, 4000);
                return;
            }
            ladybird.sendMessage("deletePasskey", passkey.id);
        });

        remove.classList.add("danger");
        item.append(siteTile(passkey.site), label, rename, remove);
        passkeysList.appendChild(item);
    }
}

window.addEventListener("hashchange", () => {
    renaming = null;
    if (location.hash === "#passwords") ladybird.sendMessage("loadPasskeys");
});
document.addEventListener("WebUILoaded", () => ladybird.sendMessage("loadPasskeys"));

document.addEventListener("WebUIMessage", event => {
    if (event.detail.name === "passkeys") {
        renderPasskeys(event.detail.data);
    }
});
