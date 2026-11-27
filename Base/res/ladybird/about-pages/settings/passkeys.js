import { registerDialogDeepLink } from "./dialog-deep-link.js";

const passkeysSettings = document.querySelector("#passkeys-settings");
const passkeysDialog = document.querySelector("#passkeys-dialog");
const passkeysClose = document.querySelector("#passkeys-close");
const passkeysList = document.querySelector("#passkeys-list");
const passkeysProtection = document.querySelector("#passkeys-protection");

const REMOVE_ICON =
    '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="2" aria-hidden="true"><path d="M3 3l10 10M13 3L3 13" /></svg>';

const dateFormatter = new Intl.DateTimeFormat("de-DE", { dateStyle: "medium" });

function renderPasskeys(data) {
    passkeysList.replaceChildren();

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
        description.textContent = `${account} · erstellt am ${dateFormatter.format(new Date(passkey.createdAt))} · ${used}`;
        label.appendChild(description);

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

        item.append(label, remove);
        passkeysList.appendChild(item);
    }
}

registerDialogDeepLink({
    hash: "passkeys",
    tab: "privacy",
    dialog: passkeysDialog,
    onOpen: () => ladybird.sendMessage("loadPasskeys"),
});

passkeysSettings.addEventListener("click", () => {
    location.hash = "passkeys";
});

passkeysClose.addEventListener("click", () => {
    passkeysDialog.close();
});

document.addEventListener("WebUIMessage", event => {
    if (event.detail.name === "passkeys" && passkeysDialog.open) {
        renderPasskeys(event.detail.data);
    }
});
