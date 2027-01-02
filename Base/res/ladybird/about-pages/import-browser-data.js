/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Taking bookmarks, history and passwords over from another browser, on the welcome page and in the settings.

import { importFileIsTooLarge, importFileTooLargeMessage } from "./import-file-limit.js";

const section = document.querySelector("#import-browser-data");
const sourcesList = section.querySelector(".import-sources");
const bookmarksOption = section.querySelector('input[name="import-bookmarks"]');
const historyOption = section.querySelector('input[name="import-history"]');
const passwordsOptionLabel = section.querySelector(".import-passwords-option");
const passwordsOption = section.querySelector('input[name="import-passwords"]');
const startButton = section.querySelector(".import-start");
const passwordsHint = section.querySelector(".import-passwords-hint");
const passwordsFile = section.querySelector('.import-passwords input[type="file"]');
const status = section.querySelector(".import-status");

// Where each browser exports its passwords, and the color of its mark.
const BROWSERS = {
    firefox: { letter: "F", color: "#e66000", export: "Firefox: about:logins öffnen, oben rechts ⋯ und „Passwörter exportieren…“" },
    chrome: { letter: "C", color: "#1a73e8", export: "Chrome: chrome://password-manager/settings öffnen und „Passwörter exportieren“" },
    brave: { letter: "B", color: "#fb542b", export: "Brave: brave://password-manager/settings öffnen und „Passwörter exportieren“" },
    opera: { letter: "O", color: "#ff1b2d", export: "Opera: opera://password-manager/settings öffnen und „Passwörter exportieren“" },
};

let sources = [];

function selectedSource() {
    return sourcesList.querySelector('input[name="import-source"]:checked')?.value ?? null;
}

function setStatus(text, isError = false) {
    status.textContent = text;
    status.classList.toggle("error", isError);
}

function updatePasswordsHint() {
    const id = selectedSource();
    const browser = id ? BROWSERS[id] : null;
    const source = sources.find(candidate => candidate.id === id);
    if (source?.passwords) {
        passwordsHint.textContent = "Kommen mit dem Haken „Passwörter“ direkt herüber. Eine CSV-Datei nur, falls das nicht klappt.";
        return;
    }
    passwordsHint.textContent = browser
        ? `${browser.export}. Wähle die Datei danach hier aus und lösche sie dann, denn sie ist unverschlüsselt.`
        : "Exportiere die Passwörter im anderen Browser als CSV-Datei, wähle sie hier aus und lösche sie danach, denn sie ist unverschlüsselt.";
}

function selectedSourceReadsPasswords() {
    return sources.find(source => source.id === selectedSource())?.passwords === true;
}

function updateStart() {
    passwordsOptionLabel.hidden = !selectedSourceReadsPasswords();
    const passwords = selectedSourceReadsPasswords() && passwordsOption.checked;
    startButton.disabled = !selectedSource() || (!bookmarksOption.checked && !historyOption.checked && !passwords);
}

function renderSources() {
    sourcesList.replaceChildren();
    if (sources.length === 0) {
        const empty = document.createElement("p");
        empty.className = "muted small";
        empty.textContent = "Auf diesem Gerät wurde kein anderer Browser gefunden. Passwörter lassen sich trotzdem aus einer Exportdatei übernehmen.";
        sourcesList.appendChild(empty);
        section.querySelector(".import-options").hidden = true;
        updatePasswordsHint();
        return;
    }
    section.querySelector(".import-options").hidden = false;
    for (const [index, source] of sources.entries()) {
        const browser = BROWSERS[source.id] ?? { letter: source.name[0], color: "" };
        const card = document.createElement("label");
        card.className = "import-source choice-card";
        const input = document.createElement("input");
        input.type = "radio";
        input.name = "import-source";
        input.value = source.id;
        input.checked = index === 0;
        input.addEventListener("change", () => {
            updatePasswordsHint();
            updateStart();
        });
        const mark = document.createElement("span");
        mark.className = "import-source-mark";
        mark.textContent = browser.letter;
        if (browser.color) mark.style.setProperty("--mark", browser.color);
        mark.setAttribute("aria-hidden", "true");
        const name = document.createElement("span");
        name.className = "import-source-name";
        name.textContent = source.name;
        card.append(input, mark, name);
        sourcesList.appendChild(card);
    }
    updatePasswordsHint();
    updateStart();
}

const numberFormatter = new Intl.NumberFormat("de-DE");
const passwordsCount = count => `${numberFormatter.format(count)} ${count === 1 ? "Passwort" : "Passwörter"}`;

startButton.addEventListener("click", () => {
    const id = selectedSource();
    if (!id) return;
    startButton.disabled = true;
    setStatus("Wird übernommen …");
    ladybird.sendMessage("importBrowserData", {
        id,
        bookmarks: bookmarksOption.checked,
        history: historyOption.checked,
        passwords: selectedSourceReadsPasswords() && passwordsOption.checked,
    });
});

bookmarksOption.addEventListener("change", updateStart);
historyOption.addEventListener("change", updateStart);
passwordsOption.addEventListener("change", updateStart);

passwordsFile.addEventListener("change", async () => {
    const file = passwordsFile.files[0];
    passwordsFile.value = "";
    if (!file) return;
    if (importFileIsTooLarge(file)) {
        setStatus(importFileTooLargeMessage, true);
        return;
    }
    setStatus("Passwörter werden übernommen …");
    ladybird.sendMessage("importPasswordsCsv", await file.text());
});

document.addEventListener("WebUIMessage", event => {
    const { name, data } = event.detail;
    if (name === "importSources") {
        sources = data;
        renderSources();
    } else if (name === "browserDataImported") {
        updateStart();
        if (data.error) {
            setStatus(data.error, true);
            return;
        }
        const source = sources.find(source => source.id === data.id)?.name ?? "dem anderen Browser";
        const parts = [];
        if (bookmarksOption.checked) parts.push(`${numberFormatter.format(data.bookmarks)} Lesezeichen`);
        if (historyOption.checked) parts.push(`${numberFormatter.format(data.history)} Seiten aus dem Verlauf`);
        if (data.passwords !== undefined) parts.push(passwordsCount(data.passwords));
        const failed = data.bookmarksError || data.historyError;
        let text = parts.length ? `Aus ${source} übernommen: ${parts.join(", ").replace(/, ([^,]*)$/, " und $1")}.` : "";
        if (failed) text += " Ein Teil ließ sich nicht lesen.";
        if (data.passwordsSkipped)
            text += ` ${passwordsCount(data.passwordsSkipped)} ${data.passwordsSkipped === 1 ? "war" : "waren"} schon gespeichert.`;
        if (data.passwordsUnreadable)
            text += ` ${passwordsCount(data.passwordsUnreadable)} ${data.passwordsUnreadable === 1 ? "ließ" : "ließen"} sich nicht entschlüsseln; nimm dafür die Exportdatei.`;
        if (data.passwordsError) text += ` ${data.passwordsError}`;
        setStatus(text.trim(), Boolean(data.passwordsError) && !parts.length);
    } else if (name === "passwordsImported") {
        if (data.error) {
            setStatus(data.error, true);
            return;
        }
        const skipped = data.skipped ? ` ${numberFormatter.format(data.skipped)} waren schon gespeichert oder unvollständig.` : "";
        setStatus(`${numberFormatter.format(data.imported)} Passwörter übernommen.${skipped}`);
    }
});

document.addEventListener("WebUILoaded", () => ladybird.sendMessage("loadImportSources"));
