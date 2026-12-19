// The fonts and font sizes for web pages, as in the font settings of Brave and Chrome. An empty family is the
// platform's default for its generic family.
const sizeChoice = document.querySelector("#font-size-choice");
const sizeCustom = document.querySelector("#font-size-custom");
const monospaceSize = document.querySelector("#font-monospace-size");
const familySelects = [...document.querySelectorAll(".font-family-select")];
const status = document.querySelector("#font-settings-status");
const reset = document.querySelector("#font-settings-reset");

const DEFAULTS = {
    standardFamily: "",
    serifFamily: "",
    sansSerifFamily: "",
    monospaceFamily: "",
    defaultFontSize: 16,
    defaultMonospaceFontSize: 13,
};
const PRESET_SIZES = ["9", "12", "16", "20", "24"];
const MIN_SIZE = 9;
const MAX_SIZE = 72;

let FONTS = { ...DEFAULTS };
let families = [];

function clampedSize(value, fallback) {
    const size = Math.round(Number(value));
    if (!Number.isFinite(size)) return fallback;
    return Math.min(MAX_SIZE, Math.max(MIN_SIZE, size));
}

function fillFamilySelect(select) {
    const chosen = FONTS[select.dataset.key] || "";
    const options = [new Option("Systemstandard", "")];
    for (const family of families) options.push(new Option(family, family));
    // A chosen family that is no longer installed stays visible, so the choice is not lost silently.
    if (chosen && !families.includes(chosen)) options.push(new Option(`${chosen} (nicht installiert)`, chosen));
    select.replaceChildren(...options);
    select.value = chosen;
}

function showFonts() {
    for (const select of familySelects) fillFamilySelect(select);

    const size = String(FONTS.defaultFontSize);
    const isPreset = PRESET_SIZES.includes(size);
    sizeChoice.value = isPreset ? size : "custom";
    sizeCustom.hidden = isPreset;
    if (document.activeElement !== sizeCustom) sizeCustom.value = FONTS.defaultFontSize;
    if (document.activeElement !== monospaceSize) monospaceSize.value = FONTS.defaultMonospaceFontSize;

    const isDefault = Object.keys(DEFAULTS).every(key => FONTS[key] === DEFAULTS[key]);
    reset.disabled = isDefault;
}

function saveFonts() {
    ladybird.sendMessage("setFonts", FONTS);
    status.textContent = "Gespeichert. Offene Seiten übernehmen die Schriften sofort.";
    showFonts();
}

for (const select of familySelects) {
    select.addEventListener("change", () => {
        FONTS[select.dataset.key] = select.value;
        saveFonts();
    });
}

sizeChoice.addEventListener("change", () => {
    if (sizeChoice.value === "custom") {
        sizeCustom.hidden = false;
        sizeCustom.value = FONTS.defaultFontSize;
        sizeCustom.focus();
        return;
    }
    FONTS.defaultFontSize = Number(sizeChoice.value);
    saveFonts();
});

sizeCustom.addEventListener("change", () => {
    FONTS.defaultFontSize = clampedSize(sizeCustom.value, FONTS.defaultFontSize);
    sizeCustom.value = FONTS.defaultFontSize;
    saveFonts();
});

monospaceSize.addEventListener("change", () => {
    FONTS.defaultMonospaceFontSize = clampedSize(monospaceSize.value, FONTS.defaultMonospaceFontSize);
    monospaceSize.value = FONTS.defaultMonospaceFontSize;
    saveFonts();
});

reset.addEventListener("click", () => {
    FONTS = { ...DEFAULTS };
    saveFonts();
    status.textContent = "Standardschriften und -größen wiederhergestellt.";
});

function loadSettings(settings) {
    if (!Object.hasOwn(settings, "fonts")) return;
    FONTS = { ...DEFAULTS, ...(settings.fonts || {}) };
    FONTS.defaultFontSize = clampedSize(FONTS.defaultFontSize, DEFAULTS.defaultFontSize);
    FONTS.defaultMonospaceFontSize = clampedSize(FONTS.defaultMonospaceFontSize, DEFAULTS.defaultMonospaceFontSize);
    showFonts();
}

document.addEventListener("WebUIMessage", event => {
    if (event.detail.name === "loadSettings") {
        loadSettings(event.detail.data);
    } else if (event.detail.name === "fontFamilies") {
        families = Array.isArray(event.detail.data) ? event.detail.data.filter(family => typeof family === "string") : [];
        showFonts();
    }
});

document.addEventListener("WebUILoaded", () => ladybird.sendMessage("loadFontFamilies"));

