// The downloads page: one compact row per download, grouped by day. Like the downloads pages of other browsers it has
// no pages to click through: it shows the newest rows first and adds more while the list is scrolled, so that even
// thousands of downloads open at once and only the rows on screen and just below cost any work.

import { dayKey, dayTitle, fileKind, icon, isActive, metaLabel, pluralize, statusLabel, timeLabel } from "./downloads-format.js";

const ROWS_PER_STEP = 60;

const summary = document.querySelector("#downloads-summary");
const emptyState = document.querySelector("#downloads-empty");
const emptyTitle = document.querySelector("#downloads-empty-title");
const emptyText = document.querySelector("#downloads-empty-text");
const groupsElement = document.querySelector("#downloads-groups");
const moreElement = document.querySelector("#downloads-more");
const searchField = document.querySelector("#downloads-search");
const pruneButton = document.querySelector("#prune-inactive-downloads");

const downloads = new Map();
let sortedIds = [];
let sortIsStale = true;
let shownLimit = ROWS_PER_STEP;
const rows = new Map();
const sections = new Map();
let openMenu = null;

function createElement(tagName, properties = {}, children = []) {
    const element = document.createElement(tagName);
    Object.assign(element, properties);
    element.append(...children);
    return element;
}

function send(message, download) {
    ladybird.sendMessage(message, { id: download.id });
}

function closeMenu() {
    if (!openMenu) return;
    openMenu.hidden = true;
    openMenu.previousElementSibling?.setAttribute("aria-expanded", "false");
    openMenu.closest(".download-row")?.classList.remove("menu-open");
    openMenu = null;
}

function iconButton(name, label, onclick, accent = false) {
    const button = createElement("button", { className: `icon-button${accent ? " accent" : ""}`, title: label, onclick });
    button.setAttribute("aria-label", label);
    button.append(icon(name));
    return button;
}

function menuItem(label, onclick) {
    return createElement("button", {
        className: "menu-item",
        textContent: label,
        onclick: () => {
            closeMenu();
            onclick();
        },
    });
}

function updateActions(actions, download) {
    const key = `${download.status}:${download.canResume === true}`;
    if (actions.dataset.key === key) return;
    actions.dataset.key = key;

    const buttons = [];
    const items = [];
    if (download.status === "completed") {
        buttons.push(iconButton("folder", "Im Ordner anzeigen", () => send("showDownloadInFolder", download)));
        items.push(menuItem("Öffnen", () => send("openDownload", download)));
        items.push(menuItem("Im Ordner anzeigen", () => send("showDownloadInFolder", download)));
    } else if (download.status === "in-progress") {
        if (download.canResume) buttons.push(iconButton("pause", "Pausieren", () => send("pauseDownload", download)));
        buttons.push(iconButton("cancel", "Abbrechen", () => send("cancelDownload", download)));
    } else if (download.status === "paused") {
        buttons.push(iconButton("resume", "Fortsetzen", () => send("resumeDownload", download), true));
        buttons.push(iconButton("cancel", "Abbrechen", () => send("cancelDownload", download)));
    } else {
        buttons.push(iconButton("retry", "Erneut herunterladen", () => send("retryDownload", download), true));
        items.push(menuItem("Erneut herunterladen", () => send("retryDownload", download)));
    }
    items.push(menuItem("Download-Adresse kopieren", () => navigator.clipboard?.writeText(download.url)));
    if (!isActive(download)) items.push(menuItem("Aus der Liste entfernen", () => send("removeDownload", download)));

    const menu = createElement("div", { className: "menu-dropdown", hidden: true }, items);
    menu.setAttribute("role", "menu");
    const toggle = iconButton("more", "Weitere Aktionen", event => {
        event.stopPropagation();
        const wasOpen = openMenu === menu;
        closeMenu();
        if (wasOpen) return;
        menu.hidden = false;
        toggle.setAttribute("aria-expanded", "true");
        actions.closest(".download-row").classList.add("menu-open");
        openMenu = menu;
    });
    toggle.setAttribute("aria-haspopup", "menu");
    toggle.setAttribute("aria-expanded", "false");
    actions.replaceChildren(...buttons, toggle, menu);
}

function createRow() {
    const name = createElement("button", { className: "download-name" });
    name.addEventListener("click", () => {
        const download = downloads.get(Number(row.dataset.id));
        if (download?.status === "completed") send("openDownload", download);
    });
    const row = createElement("div", { className: "download-row" }, [
        createElement("span", { className: "file-icon" }, [createElement("span", { className: "status-mark" })]),
        createElement("div", { className: "download-main" }, [
            createElement("div", { className: "download-line" }, [name, createElement("span", { className: "download-meta" })]),
            createElement("div", { className: "download-progress" }, [createElement("div")]),
            createElement("div", { className: "download-segments" }),
        ]),
        createElement("span", { className: "download-time" }),
        createElement("div", { className: "download-actions" }),
    ]);
    row.setAttribute("role", "listitem");
    return row;
}

function updateSegments(segments, download) {
    const downloadSegments = download.segments || [];
    if (download.status !== "in-progress" || downloadSegments.length < 2) {
        if (!segments.hidden) {
            segments.hidden = true;
            segments.replaceChildren();
        }
        return;
    }
    segments.hidden = false;
    if (segments.children.length !== downloadSegments.length) {
        segments.replaceChildren(
            ...downloadSegments.map(() => createElement("div", { className: "download-segment" }, [createElement("div")]))
        );
    }
    downloadSegments.forEach((segment, index) => {
        const size = segment.end - segment.start + 1;
        const downloaded = Math.min(Math.max(segment.next - segment.start, 0), size);
        const block = segments.children[index];
        block.style.flexGrow = `${size}`;
        block.firstChild.style.width = `${(downloaded / size) * 100}%`;
    });
}

function updateProgress(progress, download) {
    progress.hidden = !isActive(download);
    if (progress.hidden) return;
    const knowsSize = download.totalSize > 0;
    const fraction = knowsSize ? Math.min(1, Math.max(download.downloadedSize / download.totalSize, 0)) : 0;
    progress.classList.toggle("indeterminate", download.status === "in-progress" && !knowsSize);
    progress.firstChild.style.width = knowsSize ? `${fraction * 100}%` : "";
    progress.setAttribute("role", "progressbar");
    progress.setAttribute("aria-label", `Fortschritt von ${download.fileName}`);
    progress.setAttribute("aria-valuemin", "0");
    progress.setAttribute("aria-valuemax", "100");
    if (knowsSize) progress.setAttribute("aria-valuenow", `${Math.floor(fraction * 100)}`);
    else progress.removeAttribute("aria-valuenow");
}

function updateRow(row, download) {
    if (row.download === download) return;
    row.download = download;
    row.dataset.id = download.id;
    row.className = `download-row ${download.status}`;

    const kind = fileKind(download.fileName);
    const fileIcon = row.firstChild;
    if (fileIcon.dataset.kind !== kind.icon + kind.color) {
        fileIcon.dataset.kind = kind.icon + kind.color;
        fileIcon.style.setProperty("--file-color", kind.color);
        fileIcon.replaceChildren(icon(kind.icon), fileIcon.lastChild);
    }
    const mark = fileIcon.lastChild;
    const markName = download.status === "in-progress" ? "active" : download.status === "completed" ? "" : download.status;
    if (mark.dataset.mark !== markName) {
        mark.dataset.mark = markName;
        mark.replaceChildren(...(markName ? [icon(markName)] : []));
        mark.title = markName ? statusLabel(download) : "";
    }

    const name = row.querySelector(".download-name");
    name.textContent = download.fileName;
    name.title = download.status === "completed" ? `Öffnen: ${download.destination}` : download.destination;
    name.disabled = download.status !== "completed";

    const meta = row.querySelector(".download-meta");
    meta.textContent = metaLabel(download);
    meta.title = `${statusLabel(download)} · ${download.url}`;

    row.querySelector(".download-time").textContent = timeLabel(download);
    updateProgress(row.querySelector(".download-progress"), download);
    updateSegments(row.querySelector(".download-segments"), download);
    updateActions(row.querySelector(".download-actions"), download);
}

function matchesSearch(download, query) {
    return `${download.fileName}\n${download.url}`.toLocaleLowerCase("de-DE").includes(query);
}

function sectionFor(key) {
    let section = sections.get(key);
    if (!section) {
        const list = createElement("div", { className: "downloads-list" });
        list.setAttribute("role", "list");
        section = createElement("section", { className: "downloads-group" }, [
            createElement("h2", { className: "downloads-group-title" }, [createElement("span"), createElement("span", { className: "group-count" })]),
            list,
        ]);
        sections.set(key, section);
    }
    return section;
}

function updateSummary() {
    let active = 0;
    let paused = 0;
    for (const download of downloads.values()) {
        if (download.status === "in-progress") ++active;
        else if (download.status === "paused") ++paused;
    }
    pruneButton.disabled = downloads.size - active - paused === 0;
    const parts = [];
    if (downloads.size > 0) parts.push(downloads.size.toLocaleString("de-DE"));
    if (active > 0) parts.push(`${active.toLocaleString("de-DE")} aktiv`);
    if (paused > 0) parts.push(`${paused.toLocaleString("de-DE")} pausiert`);
    summary.textContent = parts.join(" · ");
    summary.hidden = parts.length === 0;
    summary.classList.toggle("busy", active > 0);
}

function render() {
    if (sortIsStale) {
        sortedIds = [...downloads.values()]
            .sort((a, b) => (b.createdTime ?? 0) - (a.createdTime ?? 0) || b.id - a.id)
            .map(download => download.id);
        sortIsStale = false;
    }
    const query = searchField.value.trim().toLocaleLowerCase("de-DE");
    const sorted = sortedIds.map(id => downloads.get(id));
    const matching = query ? sorted.filter(download => matchesSearch(download, query)) : sorted;
    const shown = matching.slice(0, shownLimit);

    // Each group's title counts every matching download of its day, also those not shown yet.
    const groups = new Map();
    for (const download of matching) {
        const key = dayKey(download);
        if (!groups.has(key)) groups.set(key, { count: 0, rows: [] });
        ++groups.get(key).count;
    }

    const shownIds = new Set();
    for (const download of shown) {
        shownIds.add(download.id);
        let row = rows.get(download.id);
        if (!row) {
            row = createRow();
            rows.set(download.id, row);
        }
        updateRow(row, download);
        groups.get(dayKey(download)).rows.push(row);
    }
    // Rows that left the shown part of the list are made again once they come back.
    for (const id of rows.keys()) {
        if (!shownIds.has(id)) rows.delete(id);
    }

    const shownSections = [];
    for (const [key, group] of groups) {
        if (group.rows.length === 0) continue;
        const section = sectionFor(key);
        const [title, count] = section.firstChild.children;
        title.textContent = dayTitle(key);
        count.textContent = group.count.toLocaleString("de-DE");
        const list = section.lastChild;
        group.rows.forEach((row, index) => {
            if (list.children[index] !== row) list.insertBefore(row, list.children[index] || null);
        });
        while (list.children.length > group.rows.length) list.lastChild.remove();
        shownSections.push(section);
    }
    for (const [key, section] of sections) {
        if (!shownSections.includes(section)) sections.delete(key);
    }
    shownSections.forEach((section, index) => {
        if (groupsElement.children[index] !== section) groupsElement.insertBefore(section, groupsElement.children[index] || null);
    });
    while (groupsElement.children.length > shownSections.length) groupsElement.lastChild.remove();

    const remaining = matching.length - shown.length;
    moreElement.hidden = remaining <= 0;
    moreElement.textContent = remaining > 0 ? `${pluralize(remaining, "weiterer Download", "weitere Downloads")} beim Scrollen` : "";

    emptyState.hidden = matching.length !== 0;
    if (downloads.size === 0) {
        emptyTitle.textContent = "Noch keine Downloads";
        emptyText.textContent = "Dateien, die du herunterlädst, erscheinen hier.";
    } else {
        emptyTitle.textContent = "Keine Downloads gefunden";
        emptyText.textContent = `Kein Download passt zu „${searchField.value.trim()}“.`;
    }
    updateSummary();
    requestAnimationFrame(showMoreIfNeeded);
}

// Adds the next rows once the end of the list comes near the bottom of the window.
function showMoreIfNeeded() {
    if (moreElement.hidden) return;
    if (moreElement.getBoundingClientRect().top - window.innerHeight > 600) return;
    shownLimit += ROWS_PER_STEP;
    render();
}

// Progress arrives about ten times a second. The page shows it at most four times a second, while a download that
// starts, finishes, pauses or fails shows so at once.
const RENDER_INTERVAL_MS = 250;
let renderTimer = null;
const pendingProgress = new Set();

function renderNow() {
    if (renderTimer !== null) {
        clearTimeout(renderTimer);
        renderTimer = null;
    }
    pendingProgress.clear();
    render();
}

function flushProgress() {
    renderTimer = null;
    for (const id of pendingProgress) {
        const row = rows.get(id);
        if (row && downloads.has(id)) updateRow(row, downloads.get(id));
    }
    pendingProgress.clear();
    updateSummary();
}

function updateDownload(download) {
    const previous = downloads.get(download.id);
    downloads.set(download.id, download);
    if (!previous || previous.createdTime !== download.createdTime) sortIsStale = true;

    // A download that only moved on changes its own row, which needs no new layout of the list.
    if (previous && previous.status === download.status && download.status === "in-progress") {
        pendingProgress.add(download.id);
        if (renderTimer === null) renderTimer = setTimeout(flushProgress, RENDER_INTERVAL_MS);
        return;
    }
    renderNow();
}

function removeDownload(id) {
    downloads.delete(id);
    rows.delete(id);
    sortIsStale = true;
    renderNow();
}

let searchTimer = null;
searchField.addEventListener("input", () => {
    clearTimeout(searchTimer);
    searchTimer = setTimeout(() => {
        shownLimit = ROWS_PER_STEP;
        window.scrollTo(0, 0);
        render();
    }, downloads.size > 2000 ? 120 : 0);
});
window.addEventListener("scroll", showMoreIfNeeded, { passive: true });
window.addEventListener("resize", showMoreIfNeeded, { passive: true });
document.addEventListener("click", closeMenu);
document.addEventListener("keydown", event => {
    if (event.key === "Escape") closeMenu();
    // Like other browsers' downloads pages, Ctrl+F or / looks through the downloads.
    if ((event.key === "/" && document.activeElement !== searchField) || ((event.ctrlKey || event.metaKey) && event.key === "f")) {
        event.preventDefault();
        searchField.focus();
        searchField.select();
    }
});
pruneButton.addEventListener("click", () => ladybird.sendMessage("pruneInactiveDownloads"));

document.addEventListener("WebUILoaded", () => ladybird.sendMessage("loadDownloads"));
document.addEventListener("WebUIMessage", event => {
    const { name, data } = event.detail;
    if (name === "loadDownloads") {
        downloads.clear();
        rows.clear();
        for (const download of data) downloads.set(download.id, download);
        sortIsStale = true;
        renderNow();
    } else if (name === "downloadAdded" || name === "downloadUpdated") {
        updateDownload(data);
    } else if (name === "downloadRemoved") {
        removeDownload(data);
    }
});
