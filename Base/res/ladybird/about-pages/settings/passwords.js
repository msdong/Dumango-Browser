import { importFileIsTooLarge, importFileTooLargeMessage } from "../import-file-limit.js";
import { showSiteFavicon } from "./site-favicons.js";

const passwordsSettings = document.querySelector("#passwords-settings");
const passwordsDialog = document.querySelector("#passwords-dialog");
const passwordsProtection = document.querySelector("#passwords-protection");
const passwordsUnlock = document.querySelector("#passwords-unlock");
const passwordsUnlockInput = document.querySelector("#passwords-unlock-input");
const passwordsSearch = document.querySelector("#passwords-search");
const passwordsList = document.querySelector("#passwords-list");
const passwordsCount = document.querySelector("#passwords-count");
const passwordsMore = document.querySelector("#passwords-more");
const passwordsNeverSaved = document.querySelector("#passwords-never-saved");
const masterPasswordDescription = document.querySelector("#master-password-description");
const masterPasswordForm = document.querySelector("#master-password-form");
const masterPasswordInput = document.querySelector("#master-password-input");
const masterPasswordRepeat = document.querySelector("#master-password-repeat");
const masterPasswordSubmit = document.querySelector("#master-password-submit");
const masterPasswordRemove = document.querySelector("#master-password-remove");
const masterPasswordHint = document.querySelector("#master-password-hint");
const passwordsProtectionWarning = document.querySelector("#passwords-protection-warning");
const passwordsProtectionWarningButton = document.querySelector("#passwords-protection-warning-button");
const masterPasswordStrength = document.querySelector("#master-password-strength");
const masterPasswordStrengthLabel = document.querySelector("#master-password-strength-label");
const systemUnlockGroup = document.querySelector("#system-unlock-group");
const systemUnlockToggle = document.querySelector("#system-unlock-toggle");
const systemUnlockHint = document.querySelector("#system-unlock-hint");
const passwordLeakToggle = document.querySelector("#password-leak-toggle");
const passwordsPrivateToggle = document.querySelector("#passwords-private-toggle");
const passwordLeakRunRow = document.querySelector("#password-leak-run-row");
const passwordLeakRun = document.querySelector("#password-leak-run");
const passwordLeakStatus = document.querySelector("#password-leak-status");
const passwordLeakList = document.querySelector("#password-leak-list");

const icon = path =>
    `<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true">${path}</svg>`;
const SHOW_ICON = icon('<path d="M1.5 8s2.4-4.5 6.5-4.5S14.5 8 14.5 8s-2.4 4.5-6.5 4.5S1.5 8 1.5 8z" /><circle cx="8" cy="8" r="2" />');
const HIDE_ICON = icon('<path d="M2 2l12 12M6.6 3.7A6.6 6.6 0 0 1 8 3.5C12.1 3.5 14.5 8 14.5 8a11 11 0 0 1-1.9 2.5M4.1 5.1A11 11 0 0 0 1.5 8S3.9 12.5 8 12.5a6.3 6.3 0 0 0 2.6-.6" />');
const COPY_ICON = icon('<rect x="5" y="5" width="8.5" height="8.5" rx="1.5" /><path d="M3 10.5V3.5A1 1 0 0 1 4 2.5h6.5" />');
const REMOVE_ICON = icon('<path d="M3 3l10 10M13 3L3 13" />');
const EDIT_ICON = icon('<path d="M10.5 2.5l3 3L6 13H3v-3z" /><path d="M9 4l3 3" />');

const MASKED = "••••••••";
const dateFormatter = new Intl.DateTimeFormat("de-DE", { dateStyle: "medium" });

// The list shows a page of sign-ins at a time, so a large collection stays quick to scroll and search.
const PAGE_SIZE = 25;
let shown = PAGE_SIZE;
let searchTimer = null;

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

// A tile with the site's first letter, tinted by its name, stands in for a site icon until the favicon the browser
// stored while visiting the site is found. No icon is fetched, which would tell every saved site that its sign-in is
// kept here.
function siteTile(origin) {
    const tile = document.createElement("span");
    tile.className = "site-tile";
    tile.setAttribute("aria-hidden", "true");
    let host = origin;
    try {
        host = new URL(origin).hostname;
    } catch {}
    host = host.replace(/^www\./, "");
    tile.textContent = (host.match(/[\p{L}\p{N}]/u) ?? ["?"])[0];
    let hash = 0;
    for (const character of host) hash = (hash * 31 + character.codePointAt(0)) >>> 0;
    tile.style.setProperty("--tile-hue", String(hash % 360));
    showSiteFavicon(tile, origin);
    return tile;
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
        "Die Passwörter sind verschlüsselt gespeichert; ihr Schlüssel liegt in einer Datei, die nur du lesen kannst.";
    passwordsUnlock.hidden = !state.locked;
    // NB: A key in a file protects the passwords only as long as nobody else gets at the file.
    passwordsProtectionWarning.hidden = state.protection !== "file";

    masterPasswordDescription.textContent = state.masterPasswordSet
        ? "Schützt deine Passwörter und Passkeys. Du kannst es hier ändern."
        : `Schützt Passwörter und Passkeys. Es wird nirgends gespeichert und lässt sich nicht wiederherstellen. Mindestens ${state.minimumLength} Zeichen.`;
    masterPasswordInput.placeholder = state.masterPasswordSet ? "Neues Master-Passwort" : "Master-Passwort";
    masterPasswordSubmit.textContent = state.masterPasswordSet ? "Ändern" : "Festlegen";
    masterPasswordForm.hidden = state.locked;
    masterPasswordRemove.hidden = !state.masterPasswordSet || state.locked;
    systemUnlockGroup.hidden = !state.masterPasswordSet || !state.systemUnlockAvailable;
    systemUnlockToggle.checked = !!state.unlockWithSystem;
    // NB: While the passwords are locked, the switch says why it cannot be turned on, instead of not reacting.
    systemUnlockToggle.disabled = false;
    if (state.locked && !state.unlockWithSystem)
        systemUnlockHint.textContent = "Entsperre zuerst die Passwörter mit deinem Master-Passwort, dann lässt sich das einschalten.";
    else if (systemUnlockHint.textContent.startsWith("Entsperre zuerst"))
        systemUnlockHint.textContent = "";
}

function renderLogins() {
    passwordsList.replaceChildren();
    passwordsMore.hidden = true;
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
        passwordsCount.textContent = state.logins.length ? `0 von ${state.logins.length}` : "";
        return;
    }

    passwordsCount.textContent =
        logins.length === state.logins.length ? `${state.logins.length}` : `${logins.length} von ${state.logins.length}`;
    const page = logins.slice(0, Math.max(shown, PAGE_SIZE));
    const rest = logins.length - page.length;
    passwordsMore.hidden = rest <= 0;
    passwordsMore.textContent = `${Math.min(rest, PAGE_SIZE)} weitere anzeigen (noch ${rest})`;

    for (const login of page) {
        const item = document.createElement("div");
        item.className = "dialog-list-item";
        item.setAttribute("role", "listitem");

        const label = document.createElement("div");
        label.className = "dialog-list-item-label";
        label.textContent = siteName(login.site);

        const account = document.createElement("p");
        account.className = "description password-account";
        account.textContent = login.username || "Ohne Benutzername";
        const description = document.createElement("p");
        description.className = "description password-meta";
        const value = document.createElement("span");
        value.className = "password-value";
        value.textContent = revealed.get(login.id) ?? MASKED;
        const used = login.lastUsedAt
            ? `zuletzt benutzt am ${dateFormatter.format(new Date(login.lastUsedAt))}`
            : `gespeichert am ${dateFormatter.format(new Date(login.changedAt))}`;
        description.append(value, ` · ${used}`);
        label.append(account, description);
        if (login.leakCount) {
            const warning = document.createElement("p");
            warning.className = "description password-leak-warning";
            warning.textContent = "In Datenlecks gefunden. Ändere dieses Passwort.";
            label.appendChild(warning);
        }

        if (editing === login.id) {
            item.appendChild(editForm(login));
            passwordsList.appendChild(item);
            continue;
        }
        item.append(siteTile(login.site), label);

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
        remove.classList.add("danger");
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
            siteTile(origin),
            label,
            iconButton(REMOVE_ICON, `Speichern für ${siteName(origin)} wieder anbieten`, () =>
                ladybird.sendMessage("allowSavingPasswordsOn", origin)
            )
        );
        passwordsNeverSaved.appendChild(item);
    }
}

const countFormatter = new Intl.NumberFormat("de-DE");

function renderLeakCheck() {
    passwordLeakToggle.checked = !!state.leakCheck;
    passwordLeakRunRow.hidden = !state.leakCheck;
    passwordLeakList.replaceChildren();
    passwordLeakList.hidden = true;
    if (!state.leakCheck) return;

    passwordLeakRun.disabled = state.locked || state.leakCheckRunning || state.logins.length === 0;
    if (state.locked) {
        passwordLeakStatus.textContent = "Entsperre zuerst die Passwörter.";
        return;
    }
    if (state.leakCheckRunning) {
        passwordLeakStatus.textContent = "Wird geprüft…";
        return;
    }
    if (!state.leakCheckedAt) {
        passwordLeakStatus.textContent = state.logins.length === 0 ? "Noch keine Passwörter gespeichert." : "Noch nicht geprüft.";
        return;
    }

    const leaked = state.logins.filter(login => login.leakCount);
    const time = new Intl.DateTimeFormat("de-DE", { timeStyle: "short" }).format(new Date(state.leakCheckedAt));
    if (state.leakCheckFailed)
        passwordLeakStatus.textContent = `Nicht alle Passwörter ließen sich prüfen (${state.leakCheckChecked} geprüft). Ist das Gerät online?`;
    else if (leaked.length === 0) passwordLeakStatus.textContent = `Keines in bekannten Datenlecks gefunden. Geprüft um ${time} Uhr.`;
    else
        passwordLeakStatus.textContent =
            leaked.length === 1
                ? `1 Passwort in Datenlecks gefunden. Geprüft um ${time} Uhr.`
                : `${leaked.length} Passwörter in Datenlecks gefunden. Geprüft um ${time} Uhr.`;

    if (leaked.length === 0) return;
    passwordLeakList.hidden = false;
    for (const login of leaked.sort((a, b) => siteName(a.site).localeCompare(siteName(b.site)))) {
        const item = document.createElement("div");
        item.className = "dialog-list-item";
        item.setAttribute("role", "listitem");
        const label = document.createElement("div");
        label.className = "dialog-list-item-label";
        label.textContent = siteName(login.site);
        const detail = document.createElement("p");
        detail.className = "password-meta";
        detail.textContent = `${login.username || "Ohne Benutzername"} · ${countFormatter.format(login.leakCount)}-mal in Datenlecks gesehen`;
        label.appendChild(detail);
        item.append(siteTile(login.site), label);
        if (login.site.startsWith("https://")) {
            const open = document.createElement("button");
            open.className = "secondary-button";
            open.textContent = "Website öffnen";
            open.addEventListener("click", () => ladybird.sendMessage("openLinkInNewTab", login.site));
            item.appendChild(open);
        }
        passwordLeakList.appendChild(item);
    }
}

function render() {
    passwordsPrivateToggle.checked = state.offerInPrivateWindows !== false;
    renderProtection();
    renderLogins();
    renderNeverSaved();
    renderLeakCheck();
    // NB: The check runs once a session by itself, when the user who turned it on opens the passwords.
    if (state.leakCheck && !state.locked && !state.leakCheckRunning && !state.leakCheckedAt && state.logins.length > 0 && location.hash === "#passwords")
        ladybird.sendMessage("checkPasswordLeaks");
}

passwordsPrivateToggle.addEventListener("change", () => {
    ladybird.sendMessage("setOfferLoginsInPrivateWindows", passwordsPrivateToggle.checked);
});

passwordLeakToggle.addEventListener("change", () => {
    ladybird.sendMessage("setPasswordLeakCheck", passwordLeakToggle.checked);
});

passwordLeakRun.addEventListener("click", () => {
    passwordLeakRun.disabled = true;
    passwordLeakStatus.textContent = "Wird geprüft…";
    ladybird.sendMessage("checkPasswordLeaks");
});

passwordsSettings.addEventListener("click", () => {
    location.hash = "passwords";
});

// NB: Revealed passwords are forgotten when the tab is left, and the list is read again when it is shown.
function syncWithTab() {
    revealed.clear();
    editing = null;
    shown = PAGE_SIZE;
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
    clearTimeout(searchTimer);
    searchTimer = setTimeout(() => {
        shown = PAGE_SIZE;
        if (state) renderLogins();
    }, 120);
});

passwordsMore.addEventListener("click", () => {
    shown += PAGE_SIZE;
    renderLogins();
});

passwordsUnlock.addEventListener("submit", event => {
    event.preventDefault();
    if (passwordsUnlockInput.value) ladybird.sendMessage("unlockPasswords", passwordsUnlockInput.value);
});

// A rough estimate of how hard the master password is to guess, which stays on this page: 0 is very weak, 3 strong.
function masterPasswordStrengthOf(password) {
    const kinds = [/\p{Ll}/u, /\p{Lu}/u, /\p{Nd}/u, /[^\p{L}\p{Nd}]/u].filter(kind => kind.test(password)).length;
    let score = 0;
    if (password.length >= state.minimumLength) score++;
    if (password.length >= 12) score++;
    if (password.length >= 16 || (password.length >= 12 && kinds >= 3)) score++;
    if (kinds <= 1 && password.length < 20) score--;
    const repetitive = new Set(password).size <= password.length / 3 || /(.)\1\1/u.test(password);
    const common = /^(?:passwor|passw|kennwor|qwert|qwertz|asdf|12345|abc12|letmein|hallo|admin)/iu.test(password);
    if (repetitive || common) score -= 2;
    return Math.max(0, Math.min(3, score));
}

function renderMasterPasswordStrength() {
    const password = masterPasswordInput.value;
    masterPasswordStrength.hidden = password.length === 0;
    if (password.length === 0) {
        return;
    }
    const strength = masterPasswordStrengthOf(password);
    const levels = [
        ["Sehr schwach", "var(--error)"],
        ["Schwach", "var(--warning-icon)"],
        ["Gut", "var(--accent)"],
        ["Stark", "var(--success)"],
    ];
    masterPasswordStrength.style.setProperty("--strength", `${(strength + 1) * 25}%`);
    masterPasswordStrength.style.setProperty("--strength-color", levels[strength][1]);
    masterPasswordStrengthLabel.textContent = levels[strength][0];
}

masterPasswordInput.addEventListener("input", renderMasterPasswordStrength);

passwordsProtectionWarningButton.addEventListener("click", () => {
    masterPasswordInput.scrollIntoView({ block: "center" });
    masterPasswordInput.focus();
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

systemUnlockToggle.addEventListener("change", () => {
    ladybird.sendMessage("setUnlockWithSystem", systemUnlockToggle.checked);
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

const passwordsExportForm = document.querySelector("#passwords-export-form");
const passwordsExportMaster = document.querySelector("#passwords-export-master");
const passwordsExportInput = document.querySelector("#passwords-export-input");
const passwordsExportRepeat = document.querySelector("#passwords-export-repeat");
const passwordsImportForm = document.querySelector("#passwords-import-form");
const passwordsImportFile = document.querySelector("#passwords-import-file");
const passwordsImportFileName = document.querySelector("#passwords-import-file-name");
const passwordsImportInput = document.querySelector("#passwords-import-input");
const passwordsTransferHint = document.querySelector("#passwords-transfer-hint");
const passwordsExportLocked = document.querySelector("#passwords-export-locked");
const passwordsExportFormat = document.querySelector("#passwords-export-format");
const passwordsExportDescription = document.querySelector("#passwords-export-description");
const passwordsExportCsvWarning = document.querySelector("#passwords-export-csv-warning");
const passwordsExportCsvConfirmRow = document.querySelector("#passwords-export-csv-confirm-row");
const passwordsExportCsvConfirm = document.querySelector("#passwords-export-csv-confirm");

// CSV needs no password for the file, as it is not encrypted; it shows a warning instead and asks to be confirmed.
function renderExportFormat() {
    const isCsv = passwordsExportFormat.value === "csv";
    passwordsExportInput.hidden = isCsv;
    passwordsExportRepeat.hidden = isCsv;
    passwordsExportDescription.hidden = isCsv;
    passwordsExportCsvWarning.hidden = !isCsv;
    passwordsExportCsvConfirmRow.hidden = !isCsv;
    if (!isCsv) passwordsExportCsvConfirm.checked = false;
    passwordsTransferHint.textContent = "";
}

passwordsExportFormat.addEventListener("change", renderExportFormat);
// The same as the browser's: a file password shorter than this is refused.
const MINIMUM_EXPORT_PASSWORD_LENGTH = 12;

function renderPasswordTransfer() {
    // Exporting needs the master password once more, where there is one, and passwords that are unlocked.
    passwordsExportMaster.hidden = !state.masterPasswordSet;
    passwordsExportForm.hidden = state.locked;
    // NB: While the passwords are locked, the export says why it is not there, instead of being gone without a word.
    passwordsExportLocked.hidden = !state.locked;
}

document.querySelector("#passwords-export-unlock").addEventListener("click", () => {
    document.dispatchEvent(new CustomEvent("ShowCredentialsSegment", { detail: "passwords" }));
    document.querySelector("#passwords-unlock-input")?.focus();
});

passwordsExportForm.addEventListener("submit", event => {
    event.preventDefault();
    const format = passwordsExportFormat.value;
    if (format === "csv") {
        if (!passwordsExportCsvConfirm.checked) {
            passwordsTransferHint.textContent = "Bitte bestätige zuerst, dass die CSV-Datei unverschlüsselt ist.";
            return;
        }
        if (state.masterPasswordSet && !passwordsExportMaster.value) {
            passwordsTransferHint.textContent = "Bitte bestätige das Exportieren mit deinem Master-Passwort.";
            return;
        }
        passwordsTransferHint.textContent = "Wird gespeichert…";
        ladybird.sendMessage("exportPasswords", {
            format,
            unencryptedConfirmed: true,
            masterPassword: passwordsExportMaster.value,
        });
        return;
    }
    const password = passwordsExportInput.value;
    if (password.length < MINIMUM_EXPORT_PASSWORD_LENGTH) {
        passwordsTransferHint.textContent = `Das Passwort für die Datei braucht mindestens ${MINIMUM_EXPORT_PASSWORD_LENGTH} Zeichen.`;
        return;
    }
    if (password !== passwordsExportRepeat.value) {
        passwordsTransferHint.textContent = "Die beiden Eingaben stimmen nicht überein.";
        return;
    }
    if (state.masterPasswordSet && !passwordsExportMaster.value) {
        passwordsTransferHint.textContent = "Bitte bestätige das Exportieren mit deinem Master-Passwort.";
        return;
    }
    passwordsTransferHint.textContent = "Wird verschlüsselt…";
    ladybird.sendMessage("exportPasswords", { format, password, masterPassword: passwordsExportMaster.value });
});

passwordsImportFileName.addEventListener("click", () => passwordsImportFile.click());

passwordsImportFile.addEventListener("change", () => {
    const file = passwordsImportFile.files[0];
    passwordsImportFileName.textContent = file ? file.name : "Datei wählen…";
    passwordsTransferHint.textContent = "";
});

passwordsImportForm.addEventListener("submit", async event => {
    event.preventDefault();
    const file = passwordsImportFile.files[0];
    if (!file) {
        passwordsTransferHint.textContent = "Bitte wähle zuerst die Datei.";
        return;
    }
    if (importFileIsTooLarge(file)) {
        passwordsTransferHint.textContent = importFileTooLargeMessage;
        return;
    }
    if (!passwordsImportInput.value) {
        passwordsTransferHint.textContent = "Bitte gib das Passwort der Datei ein.";
        return;
    }
    passwordsTransferHint.textContent = "Wird entschlüsselt…";
    ladybird.sendMessage("importPasswordExport", { contents: await file.text(), password: passwordsImportInput.value });
});

document.addEventListener("WebUIMessage", event => {
    const { name, data } = event.detail;

    if (name === "passwords") {
        state = data;
        // Revealed passwords and an open edit form go as soon as the passwords lock.
        if (state.locked) {
            revealed.clear();
            editing = null;
        }
        render();
        renderPasswordTransfer();
    } else if (name === "passwordLeakProgress") {
        if (state.leakCheck && data.total > 0)
            passwordLeakStatus.textContent = `Wird geprüft… ${data.checked} von ${data.total}`;
    } else if (name === "passwordsExported") {
        if (data.cancelled) {
            passwordsTransferHint.textContent = "";
            return;
        }
        passwordsExportMaster.value = "";
        if (data.error) {
            passwordsTransferHint.textContent = data.error;
            return;
        }
        passwordsExportInput.value = "";
        passwordsExportRepeat.value = "";
        passwordsExportCsvConfirm.checked = false;
        const what = `${data.count} ${data.count === 1 ? "Anmeldung" : "Anmeldungen"}`;
        passwordsTransferHint.textContent = data.encrypted
            ? `${what} verschlüsselt gespeichert als ${data.fileName}.`
            : `${what} UNVERSCHLÜSSELT gespeichert als ${data.fileName}. Lösche die Datei, sobald du sie importiert hast.`;
    } else if (name === "passwordExportImported") {
        if (data.error) {
            passwordsTransferHint.textContent = data.error;
            return;
        }
        passwordsImportInput.value = "";
        passwordsImportFile.value = "";
        passwordsImportFileName.textContent = "Datei wählen…";
        const skipped = data.skipped ? `, ${data.skipped} schon vorhanden oder übersprungen` : "";
        passwordsTransferHint.textContent = `${data.imported} ${data.imported === 1 ? "Anmeldung" : "Anmeldungen"} übernommen${skipped}.`;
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
    } else if (name === "unlockWithSystem") {
        systemUnlockToggle.checked = data.enabled;
        systemUnlockHint.textContent = data.ok
            ? data.enabled
                ? "Eingerichtet: Beim nächsten Entsperren fragt das System nach dir."
                : ""
            : data.reason ?? "Das Entsperren mit dem System ließ sich nicht einrichten.";
    } else if (name === "masterPasswordChanged") {
        masterPasswordInput.value = "";
        masterPasswordRepeat.value = "";
        renderMasterPasswordStrength();
        masterPasswordHint.textContent = data.ok
            ? "Gespeichert."
            : "Das hat nicht geklappt. Bitte versuche es noch einmal.";
    }
});
