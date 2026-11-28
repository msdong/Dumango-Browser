const passwordsSettings = document.querySelector("#passwords-settings");
const passwordsDialog = document.querySelector("#passwords-dialog");
const passwordsProtection = document.querySelector("#passwords-protection");
const passwordsUnlock = document.querySelector("#passwords-unlock");
const passwordsUnlockInput = document.querySelector("#passwords-unlock-input");
const passwordsSearch = document.querySelector("#passwords-search");
const passwordsList = document.querySelector("#passwords-list");
const passwordsNeverSaved = document.querySelector("#passwords-never-saved");
const masterPasswordDescription = document.querySelector("#master-password-description");
const masterPasswordForm = document.querySelector("#master-password-form");
const masterPasswordInput = document.querySelector("#master-password-input");
const masterPasswordRepeat = document.querySelector("#master-password-repeat");
const masterPasswordSubmit = document.querySelector("#master-password-submit");
const masterPasswordRemove = document.querySelector("#master-password-remove");
const masterPasswordHint = document.querySelector("#master-password-hint");

const icon = path =>
    `<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true">${path}</svg>`;
const SHOW_ICON = icon('<path d="M1.5 8s2.4-4.5 6.5-4.5S14.5 8 14.5 8s-2.4 4.5-6.5 4.5S1.5 8 1.5 8z" /><circle cx="8" cy="8" r="2" />');
const HIDE_ICON = icon('<path d="M2 2l12 12M6.6 3.7A6.6 6.6 0 0 1 8 3.5C12.1 3.5 14.5 8 14.5 8a11 11 0 0 1-1.9 2.5M4.1 5.1A11 11 0 0 0 1.5 8S3.9 12.5 8 12.5a6.3 6.3 0 0 0 2.6-.6" />');
const COPY_ICON = icon('<rect x="5" y="5" width="8.5" height="8.5" rx="1.5" /><path d="M3 10.5V3.5A1 1 0 0 1 4 2.5h6.5" />');
const REMOVE_ICON = icon('<path d="M3 3l10 10M13 3L3 13" />');
const EDIT_ICON = icon('<path d="M10.5 2.5l3 3L6 13H3v-3z" /><path d="M9 4l3 3" />');

const MASKED = "••••••••";
const dateFormatter = new Intl.DateTimeFormat("de-DE", { dateStyle: "medium" });

let state = null;
const revealed = new Map();
// The sign-in being edited, whose row shows fields in place of its text.
let editing = null;

function siteName(origin) {
    try {
        const url = new URL(origin);
        return url.protocol === "https:" ? url.host : `${url.host} (unverschlüsselt)`;
    } catch {
        return origin;
    }
}

function iconButton(html, title, onClick) {
    const button = document.createElement("button");
    button.className = "dialog-button";
    button.title = title;
    button.setAttribute("aria-label", title);
    button.innerHTML = html;
    button.addEventListener("click", onClick);
    return button;
}

function placeholder(text) {
    const element = document.createElement("div");
    element.className = "dialog-list-item-placeholder";
    element.textContent = text;
    return element;
}

function renderProtection() {
    passwordsProtection.textContent = {
        keystore: "Die Passwörter sind verschlüsselt gespeichert; ihr Schlüssel liegt im Schlüsselbund deines Systems.",
        master: state.locked
            ? "Die Passwörter sind mit deinem Master-Passwort geschützt. Entsperre sie, um sie anzusehen."
            : "Die Passwörter sind verschlüsselt gespeichert und mit deinem Master-Passwort geschützt.",
        memory: "Die Passwörter dieses Profils gibt es nur, solange der Browser läuft.",
    }[state.protection] ??
        "Die Passwörter sind verschlüsselt gespeichert; ihr Schlüssel liegt in einer Datei, die nur du lesen kannst. Ein Master-Passwort schützt sie zusätzlich.";
    passwordsUnlock.hidden = !state.locked;

    masterPasswordDescription.textContent = state.masterPasswordSet
        ? "Ein Master-Passwort schützt deine Passwörter und Passkeys. Du kannst es hier ändern."
        : `Ein Master-Passwort schützt deine Passwörter und Passkeys, auch wo es keinen Schlüsselbund gibt. Es wird nirgends gespeichert und lässt sich nicht wiederherstellen. Mindestens ${state.minimumLength} Zeichen.`;
    masterPasswordInput.placeholder = state.masterPasswordSet ? "Neues Master-Passwort" : "Master-Passwort";
    masterPasswordSubmit.textContent = state.masterPasswordSet ? "Ändern" : "Festlegen";
    masterPasswordForm.hidden = state.locked;
    masterPasswordRemove.hidden = !state.masterPasswordSet || state.locked;
}

function renderLogins() {
    passwordsList.replaceChildren();
    const query = passwordsSearch.value.trim().toLowerCase();
    const logins = state.logins
        .filter(login => !query || login.site.toLowerCase().includes(query) || login.username.toLowerCase().includes(query))
        .sort((a, b) => siteName(a.site).localeCompare(siteName(b.site)) || a.username.localeCompare(b.username));

    if (logins.length === 0) {
        passwordsList.appendChild(
            placeholder(
                state.logins.length === 0
                    ? "Noch keine Passwörter. Nach dem Anmelden bei einer Website fragt der Browser, ob er das Passwort speichern soll."
                    : "Keine Anmeldung passt zur Suche."
            )
        );
        return;
    }

    for (const login of logins) {
        const item = document.createElement("div");
        item.className = "dialog-list-item";
        item.setAttribute("role", "listitem");

        const label = document.createElement("div");
        label.className = "dialog-list-item-label";
        label.textContent = siteName(login.site);

        const description = document.createElement("p");
        description.className = "description";
        const account = document.createElement("span");
        account.textContent = login.username || "Ohne Benutzername";
        const value = document.createElement("span");
        value.className = "password-value";
        value.textContent = revealed.get(login.id) ?? MASKED;
        const used = login.lastUsedAt
            ? `zuletzt benutzt am ${dateFormatter.format(new Date(login.lastUsedAt))}`
            : `gespeichert am ${dateFormatter.format(new Date(login.changedAt))}`;
        description.append(account, " · ", value, ` · ${used}`);
        label.appendChild(description);

        if (editing === login.id) {
            item.appendChild(editForm(login));
            passwordsList.appendChild(item);
            continue;
        }
        item.appendChild(label);

        if (!state.locked) {
            item.appendChild(
                iconButton(EDIT_ICON, "Anmeldung bearbeiten", () => {
                    editing = login.id;
                    if (!revealed.has(login.id)) ladybird.sendMessage("revealPassword", login.id);
                    renderLogins();
                })
            );
            const isRevealed = revealed.has(login.id);
            item.appendChild(
                iconButton(isRevealed ? HIDE_ICON : SHOW_ICON, isRevealed ? "Passwort verbergen" : "Passwort anzeigen", () => {
                    if (revealed.has(login.id)) {
                        revealed.delete(login.id);
                        renderLogins();
                    } else {
                        ladybird.sendMessage("revealPassword", login.id);
                    }
                })
            );
            const copy = iconButton(COPY_ICON, "Passwort kopieren", () => ladybird.sendMessage("copyPassword", login.id));
            copy.dataset.id = login.id;
            item.appendChild(copy);
        }

        const title = `Passwort für ${siteName(login.site)} löschen`;
        const remove = iconButton(REMOVE_ICON, title, () => {
            // Deleting a password cannot be undone, so the button asks once more.
            if (remove.dataset.confirm !== "true") {
                remove.dataset.confirm = "true";
                remove.title = "Zum Löschen erneut klicken";
                remove.setAttribute("aria-label", `${title}: endgültig löschen`);
                setTimeout(() => {
                    remove.dataset.confirm = "false";
                    remove.title = title;
                    remove.setAttribute("aria-label", title);
                }, 4000);
                return;
            }
            revealed.delete(login.id);
            ladybird.sendMessage("deletePassword", login.id);
        });
        item.appendChild(remove);
        passwordsList.appendChild(item);
    }
}

function editForm(login) {
    const form = document.createElement("form");
    form.className = "password-edit";
    const username = document.createElement("input");
    username.type = "text";
    username.value = login.username;
    username.placeholder = "Benutzername";
    username.setAttribute("aria-label", `Benutzername für ${siteName(login.site)}`);
    const password = document.createElement("input");
    password.type = "password";
    password.value = revealed.get(login.id) ?? "";
    password.placeholder = "Passwort";
    password.autocomplete = "new-password";
    password.setAttribute("aria-label", `Passwort für ${siteName(login.site)}`);
    const save = document.createElement("button");
    save.type = "submit";
    save.className = "primary-button";
    save.textContent = "Speichern";
    const cancel = document.createElement("button");
    cancel.type = "button";
    cancel.className = "secondary-button";
    cancel.textContent = "Abbrechen";
    cancel.addEventListener("click", () => {
        editing = null;
        renderLogins();
    });
    form.addEventListener("submit", event => {
        event.preventDefault();
        ladybird.sendMessage("editPassword", { id: login.id, username: username.value, password: password.value });
    });
    form.append(username, password, save, cancel);
    setTimeout(() => username.focus(), 0);
    return form;
}

function renderNeverSaved() {
    passwordsNeverSaved.replaceChildren();
    if (state.neverSaved.length === 0) {
        passwordsNeverSaved.appendChild(placeholder("Keine Websites."));
        return;
    }
    for (const origin of [...state.neverSaved].sort((a, b) => siteName(a).localeCompare(siteName(b)))) {
        const item = document.createElement("div");
        item.className = "dialog-list-item";
        item.setAttribute("role", "listitem");
        const label = document.createElement("div");
        label.className = "dialog-list-item-label";
        label.textContent = siteName(origin);
        item.append(
            label,
            iconButton(REMOVE_ICON, `Speichern für ${siteName(origin)} wieder anbieten`, () =>
                ladybird.sendMessage("allowSavingPasswordsOn", origin)
            )
        );
        passwordsNeverSaved.appendChild(item);
    }
}

function render() {
    renderProtection();
    renderLogins();
    renderNeverSaved();
}

passwordsSettings.addEventListener("click", () => {
    location.hash = "passwords";
});

// NB: Revealed passwords are forgotten when the tab is left, and the list is read again when it is shown.
function syncWithTab() {
    revealed.clear();
    editing = null;
    if (location.hash === "#passwords") {
        masterPasswordHint.textContent = "";
        ladybird.sendMessage("loadPasswords");
    } else if (state) {
        renderLogins();
    }
}
window.addEventListener("hashchange", syncWithTab);
document.addEventListener("WebUILoaded", () => ladybird.sendMessage("loadPasswords"));
document.querySelector("#tab-button-passwords").addEventListener("click", () => {
    if (location.hash !== "#passwords") location.hash = "passwords";
});

passwordsSearch.addEventListener("input", () => {
    if (state) renderLogins();
});

passwordsUnlock.addEventListener("submit", event => {
    event.preventDefault();
    if (passwordsUnlockInput.value) ladybird.sendMessage("unlockPasswords", passwordsUnlockInput.value);
});

masterPasswordForm.addEventListener("submit", event => {
    event.preventDefault();
    const password = masterPasswordInput.value;
    if (password.length < state.minimumLength) {
        masterPasswordHint.textContent = `Das Master-Passwort braucht mindestens ${state.minimumLength} Zeichen.`;
        return;
    }
    if (password !== masterPasswordRepeat.value) {
        masterPasswordHint.textContent = "Die beiden Eingaben stimmen nicht überein.";
        return;
    }
    masterPasswordHint.textContent = "";
    ladybird.sendMessage("setMasterPassword", password);
});

masterPasswordRemove.addEventListener("click", () => {
    if (masterPasswordRemove.dataset.confirm !== "true") {
        masterPasswordRemove.dataset.confirm = "true";
        masterPasswordRemove.textContent = "Wirklich entfernen?";
        setTimeout(() => {
            masterPasswordRemove.dataset.confirm = "false";
            masterPasswordRemove.textContent = "Master-Passwort entfernen";
        }, 4000);
        return;
    }
    ladybird.sendMessage("removeMasterPassword");
});

document.addEventListener("WebUIMessage", event => {
    const { name, data } = event.detail;

    if (name === "passwords") {
        state = data;
        render();
    } else if (name === "passwordRevealed") {
        revealed.set(data.id, data.password);
        if (editing === data.id) {
            const field = passwordsList.querySelector('.password-edit input[type="password"]');
            if (field && !field.value) field.value = data.password;
            return;
        }
        renderLogins();
    } else if (name === "passwordEdited") {
        if (data.ok) {
            editing = null;
            revealed.delete(data.id);
        } else {
            passwordsProtection.textContent = data.error ?? "Die Anmeldung konnte nicht geändert werden.";
        }
    } else if (name === "passwordCopied") {
        const button = passwordsList.querySelector(`button[data-id="${CSS.escape(data)}"]`);
        if (button) {
            button.title = "Kopiert, wird nach 45 Sekunden aus der Zwischenablage entfernt";
            setTimeout(() => (button.title = "Passwort kopieren"), 3000);
        }
    } else if (name === "passwordsUnlocked") {
        passwordsUnlockInput.value = "";
        passwordsProtection.textContent = data.ok ? passwordsProtection.textContent : "Das Master-Passwort war nicht richtig.";
    } else if (name === "masterPasswordChanged") {
        masterPasswordInput.value = "";
        masterPasswordRepeat.value = "";
        masterPasswordHint.textContent = data.ok
            ? "Gespeichert."
            : "Das hat nicht geklappt. Bitte versuche es noch einmal.";
    }
});
