// Labels, file kinds and symbols of the downloads page.

const SVG_NS = "http://www.w3.org/2000/svg";

const ICONS = {
    open: "M9 3h4v4M13 3L7.5 8.5M11.5 9.5V12a1 1 0 0 1-1 1H4a1 1 0 0 1-1-1V5.5a1 1 0 0 1 1-1h2.5",
    folder: "M2.5 4.5a1 1 0 0 1 1-1h3l1.5 1.5h4.5a1 1 0 0 1 1 1V11.5a1 1 0 0 1-1 1h-9a1 1 0 0 1-1-1z",
    pause: "M5.5 3.5v9M10.5 3.5v9",
    resume: "M5 3.2v9.6L12.5 8z",
    cancel: "M4 4l8 8M12 4l-8 8",
    retry: "M12.5 8a4.5 4.5 0 1 1-1.3-3.2M12.5 3v2.6H9.9",
    more: "M8 3.5h.01M8 8h.01M8 12.5h.01",
    search: "M7 2.5a4.5 4.5 0 1 1 0 9a4.5 4.5 0 1 1 0-9zM10.5 10.5L14 14",
    download: "M8 2.5v8M4.5 7.5L8 11l3.5-3.5M3 13.5h10",
    file: "M4.5 2h4.8L12 4.7V13a1 1 0 0 1-1 1H4.5a1 1 0 0 1-1-1V3a1 1 0 0 1 1-1zM9 2v3h3",
    document: "M4.5 2h4.8L12 4.7V13a1 1 0 0 1-1 1H4.5a1 1 0 0 1-1-1V3a1 1 0 0 1 1-1zM9 2v3h3M5.8 8h4.4M5.8 10.5h4.4",
    sheet: "M3 3.5a1 1 0 0 1 1-1h8a1 1 0 0 1 1 1v9a1 1 0 0 1-1 1H4a1 1 0 0 1-1-1zM3 6.5h10M3 10h10M7 6.5v7",
    slides: "M2.5 3h11v7.5h-11zM8 10.5V13M5.5 13.5h5",
    image: "M3.5 2.5h9a1 1 0 0 1 1 1v9a1 1 0 0 1-1 1h-9a1 1 0 0 1-1-1v-9a1 1 0 0 1 1-1zM2.5 11l3-3 2.5 2.5 2-2 3.5 3.5M10.5 5.5h.01",
    video: "M2.5 4.5a1 1 0 0 1 1-1h6a1 1 0 0 1 1 1v7a1 1 0 0 1-1 1h-6a1 1 0 0 1-1-1zM10.5 7l3-2v6l-3-2",
    audio: "M6 12V3.5l7-1.5v8.5M6 12a1.75 1.75 0 1 1-3.5 0a1.75 1.75 0 1 1 3.5 0zM13 10.5a1.75 1.75 0 1 1-3.5 0a1.75 1.75 0 1 1 3.5 0z",
    archive: "M2.5 5h11v7.5a1 1 0 0 1-1 1h-9a1 1 0 0 1-1-1zM2 2.5h12V5H2zM6.5 7.5h3",
    package: "M8 1.8l5.5 3v6.4L8 14.2l-5.5-3V4.8zM2.5 4.8L8 7.8l5.5-3M8 7.8v6.4",
    code: "M5.5 4.5L2 8l3.5 3.5M10.5 4.5L14 8l-3.5 3.5M9 3l-2 10",
    font: "M3 13L7 3h2l4 10M4.6 9h6.8",
    // Small marks on a file's symbol for downloads that did not finish.
    failed: "M8 4.5v4M8 11.2h.01",
    canceled: "M5.5 5.5l5 5M10.5 5.5l-5 5",
    paused: "M6.5 5v6M9.5 5v6",
    active: "M8 4.5v6M5.5 8.5L8 11l2.5-2.5",
};

// NB: The kind of a file only picks its symbol and tint from its name's extension; the browser opens no file for it.
const FILE_KINDS = [
    { icon: "document", color: "#d6453d", extensions: ["pdf"] },
    { icon: "document", color: "#2f6fd6", extensions: ["doc", "docx", "odt", "rtf", "pages", "epub"] },
    { icon: "document", color: "#6b7a90", extensions: ["txt", "md", "log"] },
    { icon: "sheet", color: "#1e8e4f", extensions: ["xls", "xlsx", "ods", "csv", "tsv", "numbers"] },
    { icon: "slides", color: "#d9772b", extensions: ["ppt", "pptx", "odp", "key"] },
    { icon: "image", color: "#1f9b74", extensions: ["png", "jpg", "jpeg", "gif", "webp", "avif", "svg", "bmp", "heic", "ico", "tif", "tiff", "jxl"] },
    { icon: "video", color: "#7b4fd6", extensions: ["mp4", "mkv", "webm", "mov", "avi", "m4v", "wmv"] },
    { icon: "audio", color: "#c2418a", extensions: ["mp3", "ogg", "opus", "flac", "wav", "m4a", "aac"] },
    { icon: "archive", color: "#b9770e", extensions: ["zip", "gz", "tgz", "xz", "bz2", "zst", "7z", "rar", "tar", "iso", "img"] },
    { icon: "package", color: "#d9622b", extensions: ["exe", "msi", "rpm", "deb", "appimage", "flatpak", "flatpakref", "dmg", "pkg", "apk", "jar", "crx", "xpi"] },
    { icon: "code", color: "#5a6acf", extensions: ["sh", "bat", "cmd", "ps1", "js", "mjs", "json", "html", "htm", "css", "xml", "py", "c", "cpp", "h", "rs"] },
    { icon: "font", color: "#8a6d3b", extensions: ["ttf", "otf", "woff", "woff2"] },
];

const sizeFormatter = new Intl.NumberFormat("de-DE", { maximumFractionDigits: 1 });
const timeFormatter = new Intl.DateTimeFormat("de-DE", { hour: "2-digit", minute: "2-digit" });
const dayFormatter = new Intl.DateTimeFormat("de-DE", { weekday: "long", day: "numeric", month: "long" });
const dayWithYearFormatter = new Intl.DateTimeFormat("de-DE", { weekday: "long", day: "numeric", month: "long", year: "numeric" });
const sizeUnits = [
    { divisor: 1000 ** 4, suffix: "TB" },
    { divisor: 1000 ** 3, suffix: "GB" },
    { divisor: 1000 ** 2, suffix: "MB" },
    { divisor: 1000, suffix: "KB" },
];

export function icon(name) {
    const svg = document.createElementNS(SVG_NS, "svg");
    svg.setAttribute("viewBox", "0 0 16 16");
    svg.setAttribute("fill", name === "resume" ? "currentColor" : "none");
    svg.setAttribute("stroke", "currentColor");
    svg.setAttribute("stroke-width", name === "more" ? "2.4" : "1.5");
    svg.setAttribute("stroke-linecap", "round");
    svg.setAttribute("stroke-linejoin", "round");
    svg.setAttribute("aria-hidden", "true");
    const path = document.createElementNS(SVG_NS, "path");
    path.setAttribute("d", ICONS[name]);
    svg.append(path);
    return svg;
}

export function pluralize(count, singular, plural = `${singular}n`) {
    return `${count.toLocaleString("de-DE")} ${count === 1 ? singular : plural}`;
}

export function sizeLabel(size) {
    const unit = sizeUnits.find(candidate => size >= candidate.divisor);
    if (!unit) return `${size} Bytes`;
    return `${sizeFormatter.format(size / unit.divisor)} ${unit.suffix}`;
}

function timeRemainingLabel(seconds) {
    if (seconds < 60) return `noch ${Math.max(seconds, 1)} Sek.`;
    const totalMinutes = Math.ceil(seconds / 60);
    if (totalMinutes < 60) return `noch ${totalMinutes} Min.`;
    const hours = Math.floor(totalMinutes / 60);
    const minutes = totalMinutes % 60;
    return minutes === 0 ? `noch ${hours} Std.` : `noch ${hours} Std. ${minutes} Min.`;
}

export function statusLabel(download) {
    if (download.status === "completed") return "Abgeschlossen";
    if (download.status === "canceled") return "Abgebrochen";
    if (download.status === "failed") return "Fehlgeschlagen";
    if (download.status === "paused") return "Pausiert";
    return "Wird heruntergeladen";
}

export function sourceLabel(download) {
    try {
        return new URL(download.url).host || download.url;
    } catch {
        return download.url;
    }
}

function extensionOf(fileName) {
    const dot = fileName.lastIndexOf(".");
    if (dot <= 0 || dot === fileName.length - 1) return "";
    return fileName.slice(dot + 1).toLowerCase();
}

export function fileKind(fileName) {
    const extension = extensionOf(fileName);
    return FILE_KINDS.find(kind => kind.extensions.includes(extension)) || { icon: "file", color: "var(--muted)" };
}

export function isActive(download) {
    return download.status === "in-progress" || download.status === "paused";
}

// Rounded down, so that a download only reads 100 % once all of it is there.
export function percentLabel(download) {
    const fraction = Math.min(Math.max(download.downloadedSize / download.totalSize, 0), 1);
    return `${Math.floor(fraction * 100)} %`;
}

// The one line of facts next to a download's name.
export function metaLabel(download) {
    const parts = [];
    if (download.status === "in-progress" || download.status === "paused") {
        parts.push(download.totalSize > 0
            ? `${sizeLabel(download.downloadedSize)} von ${sizeLabel(download.totalSize)} · ${percentLabel(download)}`
            : sizeLabel(download.downloadedSize));
        if (download.status === "paused") {
            parts.push(download.error || "Pausiert");
        } else if (download.isWaitingToRetry) {
            parts.push("Server bittet um Pause, gleich neuer Versuch");
        } else {
            if (download.bytesPerSecond > 0) parts.push(`${sizeLabel(download.bytesPerSecond)}/s`);
            if (download.secondsRemaining !== null && download.secondsRemaining !== undefined)
                parts.push(timeRemainingLabel(download.secondsRemaining));
            if (download.connectionCount > 1) parts.push(`${download.connectionCount} Verbindungen`);
        }
    } else if (download.status === "failed") {
        parts.push(download.error || "Fehlgeschlagen");
    } else if (download.status === "canceled") {
        parts.push("Abgebrochen");
    } else {
        parts.push(sizeLabel(download.downloadedSize));
    }
    parts.push(sourceLabel(download));
    return parts.join(" · ");
}

export function timeLabel(download) {
    return download.createdTime ? timeFormatter.format(new Date(download.createdTime)) : "";
}

function startOfDay(time) {
    const day = new Date(time);
    day.setHours(0, 0, 0, 0);
    return day.getTime();
}

// Downloads are grouped by the day they started on, as the history shows its visits.
export function dayKey(download) {
    return download.createdTime ? startOfDay(download.createdTime) : startOfDay(Date.now());
}

export function dayTitle(key) {
    const today = startOfDay(Date.now());
    if (key === today) return "Heute";
    const yesterday = new Date(today);
    yesterday.setDate(yesterday.getDate() - 1);
    if (key === yesterday.getTime()) return "Gestern";
    const day = new Date(key);
    return (day.getFullYear() === new Date(today).getFullYear() ? dayFormatter : dayWithYearFormatter).format(day);
}
