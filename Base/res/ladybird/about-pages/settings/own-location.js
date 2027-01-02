import { registerDialogDeepLink } from "./dialog-deep-link.js";

const dialog = document.querySelector("#own-location-dialog");
const input = document.querySelector("#own-location-input");
const edit = document.querySelector("#own-location-edit");
const remove = document.querySelector("#own-location-remove");
const description = document.querySelector("#own-location-description");
const defaultDescription = description.textContent.trim().replace(/\s+/g, " ");

let current = null;

const DECIMAL = "([+-]?\\d{1,3}(?:\\.\\d+)?)";

// In the order they are tried: the marked place of a Google Maps link comes before the middle of its map.
const PATTERNS = [
    new RegExp(`!3d${DECIMAL}!4d${DECIMAL}`),
    new RegExp(`[?&]mlat=${DECIMAL}&mlon=${DECIMAL}`),
    new RegExp(`[?&](?:q|ll|query|destination)=${DECIMAL}(?:,|%2C)\\+?${DECIMAL}`, "i"),
    new RegExp(`/@${DECIMAL},${DECIMAL}`),
    new RegExp(`#map=\\d+(?:\\.\\d+)?/${DECIMAL}/${DECIMAL}`),
    new RegExp(`^\\(?${DECIMAL}°?\\s*[,;\\s]\\s*${DECIMAL}°?\\)?$`),
];
// As written in German: 52,51628; 13,37771
const GERMAN_PATTERN = /^\(?([+-]?\d{1,3},\d+)°?\s*(?:;|,\s|\s)\s*([+-]?\d{1,3},\d+)°?\)?$/;

function parseLocation(text) {
    text = text.trim();
    const german = GERMAN_PATTERN.exec(text);
    const match = german ?? PATTERNS.map(pattern => pattern.exec(text)).find(result => result);
    if (!match) {
        return null;
    }
    const [latitude, longitude] = match.slice(1, 3).map(part => Number(part.replace(",", ".")));
    if (!(Math.abs(latitude) <= 90 && Math.abs(longitude) <= 180)) {
        return null;
    }
    return { latitude, longitude };
}

function formatLocation({ latitude, longitude }) {
    return `${latitude.toFixed(6)}, ${longitude.toFixed(6)}`;
}

function render(data) {
    current = typeof data.latitude === "number" ? data : null;
    description.textContent = current
        ? `Websites mit erlaubtem Standort bekommen ${formatLocation(current)}.`
        : defaultDescription;
    edit.textContent = current ? "Ändern…" : "Festlegen…";
    remove.disabled = !current;
}

function save() {
    const location = parseLocation(input.value);
    if (!location) {
        input.setCustomValidity("Gib Breitengrad und Längengrad ein, zum Beispiel 52.51628, 13.37771.");
        input.reportValidity();
        return;
    }
    ladybird.sendMessage("setOwnLocation", `${location.latitude.toFixed(6)},${location.longitude.toFixed(6)}`);
    dialog.close();
}

registerDialogDeepLink({
    hash: "own-location",
    tab: "permissions",
    dialog,
    onOpen: () => {
        input.value = current ? formatLocation(current) : "";
        input.setCustomValidity("");
        setTimeout(() => input.focus());
    },
});

edit.addEventListener("click", () => {
    location.hash = "own-location";
});
document.querySelector("#own-location-close").addEventListener("click", () => dialog.close());
document.querySelector("#own-location-save").addEventListener("click", save);
input.addEventListener("input", () => input.setCustomValidity(""));
input.addEventListener("keydown", event => {
    if (event.key === "Enter") {
        save();
    }
});
remove.addEventListener("click", () => {
    ladybird.sendMessage("setOwnLocation", "");
    dialog.close();
});

document.addEventListener("WebUILoaded", () => ladybird.sendMessage("loadOwnLocation"));
document.addEventListener("WebUIMessage", event => {
    if (event.detail.name === "ownLocation") {
        render(event.detail.data);
    }
});
