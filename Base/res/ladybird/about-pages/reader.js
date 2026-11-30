/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// The reader view's own script. It lives in a file of its own, so that the page allows no script written into it, not
// even one an article could carry.
const fontSizes = [16, 18, 20, 22, 25, 28, 32];

function storedPreference(name, fallback) {
    try {
        return localStorage.getItem(`reader-${name}`) ?? fallback;
    } catch {
        return fallback;
    }
}

function storePreference(name, value) {
    try {
        localStorage.setItem(`reader-${name}`, value);
    } catch {
        // The preference only lasts for this page then.
    }
}

let fontSizeIndex = Math.max(0, fontSizes.indexOf(Number(storedPreference("font-size", 20))));

function applyFontSize() {
    document.documentElement.style.setProperty("--reader-font-size", `${fontSizes[fontSizeIndex]}px`);
    document.getElementById("smaller").disabled = fontSizeIndex === 0;
    document.getElementById("larger").disabled = fontSizeIndex === fontSizes.length - 1;
    storePreference("font-size", fontSizes[fontSizeIndex]);
}

function applyTheme(theme) {
    if (theme) document.documentElement.dataset.theme = theme;
    else delete document.documentElement.dataset.theme;
    for (const button of document.querySelectorAll("button[data-theme]"))
        button.setAttribute("aria-pressed", String(button.dataset.theme === theme));
    storePreference("theme", theme ?? "");
}

document.getElementById("smaller").addEventListener("click", () => {
    fontSizeIndex = Math.max(0, fontSizeIndex - 1);
    applyFontSize();
});
document.getElementById("larger").addEventListener("click", () => {
    fontSizeIndex = Math.min(fontSizes.length - 1, fontSizeIndex + 1);
    applyFontSize();
});
for (const button of document.querySelectorAll("button[data-theme]"))
    button.addEventListener("click", () => applyTheme(button.dataset.theme));
const saveButton = document.getElementById("save");
let currentArticle = null;
let savedId = null;

function savedIdFromLocation() {
    const match = /^#saved=(\d+)$/.exec(location.hash);
    return match ? Number(match[1]) : null;
}

function updateSaveButton() {
    const saved = savedId !== null;
    saveButton.textContent = saved ? "In der Leseliste ✓" : "Zur Leseliste";
    saveButton.title = saved ? "Aus der Leseliste entfernen" : "Artikel speichern, um ihn später auch offline zu lesen";
    saveButton.setAttribute("aria-pressed", String(saved));
}

document.getElementById("close").addEventListener("click", () => {
    // A saved article was opened from the reading list, so leaving it goes to its page.
    if (savedIdFromLocation() !== null && currentArticle) location.href = currentArticle.url;
    else ladybird.sendMessage("closeReaderView");
});
document.getElementById("reading-list").addEventListener("click", () => {
    location.href = "about:readinglist";
});
saveButton.addEventListener("click", () => {
    if (savedId === null) {
        ladybird.sendMessage("saveToReadingList");
    } else {
        ladybird.sendMessage("removeFromReadingList", savedId);
        savedId = null;
        updateSaveButton();
    }
});

applyFontSize();
applyTheme(storedPreference("theme", "") || null);

document.addEventListener("WebUIMessage", event => {
    if (event.detail.name === "savedToReadingList") {
        savedId = event.detail.data;
        updateSaveButton();
        return;
    }
    if (event.detail.name !== "loadReaderArticle") return;

    const article = event.detail.data;
    if (!article) {
        document.getElementById("nothing").hidden = false;
        return;
    }

    document.title = article.title;
    document.getElementById("site").textContent = article.siteName ?? article.host;
    document.getElementById("title").textContent = article.title;
    document.getElementById("byline").textContent = article.byline ? `${article.byline} · ` : "";
    const minutes = Math.max(1, Math.round(article.wordCount / 200));
    document.getElementById("reading-time").textContent = `${minutes} Min. Lesezeit`;
    const source = document.getElementById("source");
    source.href = article.url;
    source.title = article.url;
    // NB: The browser wrote the content anew from the article's text, with no script or event handler in it.
    document.getElementById("content").innerHTML = article.content;
    document.getElementById("article").hidden = false;

    currentArticle = article;
    savedId = article.savedId ?? null;
    saveButton.hidden = !article.canSave;
    updateSaveButton();
    document.getElementById("saved-hint").hidden = savedIdFromLocation() === null;
});

document.addEventListener("WebUILoaded", () => {
    const id = savedIdFromLocation();
    if (id !== null) ladybird.sendMessage("loadSavedArticle", id);
    else ladybird.sendMessage("loadReaderArticle");
});
