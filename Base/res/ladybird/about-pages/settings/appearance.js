const showMenuBar = document.querySelector("#show-menu-bar");
const showMenuBarGroup = document.querySelector("#show-menu-bar-group");
const showBookmarksBar = document.querySelector("#show-bookmarks-bar");
const interfaceTheme = document.querySelector("#interface-theme");
const websiteColorScheme = document.querySelector("#website-color-scheme");
const colorTheme = document.querySelector("#color-theme");
const showHomeButton = document.querySelector("#show-home-button");
const homePageChoice = document.querySelector("#home-page-choice");
const homePageURL = document.querySelector("#home-page-url");
const homePageHint = document.querySelector("#home-page-hint");

function segmentedValue(control) {
    return control.querySelector("input:checked")?.value;
}

function setSegmentedValue(control, value) {
    for (const input of control.querySelectorAll("input")) input.checked = input.value === value;
}

let APPEARANCE = {};

const loadFeatures = features => {
    showMenuBarGroup.classList.toggle("hidden", !features?.menuBar);
};

const loadSettings = settings => {
    if (!Object.hasOwn(settings, "appearance")) {
        return;
    }

    APPEARANCE = settings.appearance || {};

    showMenuBar.checked = !!APPEARANCE.showMenuBar;
    showBookmarksBar.value = APPEARANCE.showBookmarksBar || "always";
    showHomeButton.checked = APPEARANCE.showHomeButton !== false;
    if (document.activeElement !== homePageURL) {
        homePageChoice.value = APPEARANCE.homePage ? "custom" : "newtab";
        homePageURL.value = APPEARANCE.homePage || "";
        homePageURL.hidden = !APPEARANCE.homePage;
    }
    setSegmentedValue(interfaceTheme, APPEARANCE.interfaceTheme || "system");
    setSegmentedValue(websiteColorScheme, APPEARANCE.websiteColorScheme || "system");
    setSegmentedValue(colorTheme, APPEARANCE.colorTheme || "neutral");
};

function saveAppearance() {
    ladybird.sendMessage("setAppearance", APPEARANCE);
}

showHomeButton.addEventListener("change", () => {
    APPEARANCE.showHomeButton = showHomeButton.checked;
    saveAppearance();
});

// A home page is a web address; one typed without its scheme gets https.
function parsedHomePage(text) {
    const value = text.trim();
    if (!value) return null;
    try {
        const url = new URL(/^[a-z][a-z0-9+.-]*:/i.test(value) ? value : `https://${value}`);
        if ((url.protocol === "https:" || url.protocol === "http:") && (url.hostname.includes(".") || url.hostname === "localhost"))
            return url.href;
    } catch {}
    return null;
}

function showHomePageHint(error) {
    homePageHint.classList.toggle("error", !!error);
    homePageURL.classList.toggle("invalid", !!error);
    homePageHint.textContent = error ?? "Was das Haus-Symbol öffnet.";
}

function saveHomePage() {
    const url = parsedHomePage(homePageURL.value);
    if (!url) {
        showHomePageHint("Bitte eine gültige Adresse eingeben, etwa https://www.beispiel.de.");
        return;
    }
    showHomePageHint(null);
    homePageURL.value = url;
    APPEARANCE.homePage = url;
    saveAppearance();
}

homePageChoice.addEventListener("change", () => {
    const custom = homePageChoice.value === "custom";
    homePageURL.hidden = !custom;
    showHomePageHint(null);
    if (custom) {
        homePageURL.focus();
        if (homePageURL.value) saveHomePage();
        return;
    }
    APPEARANCE.homePage = "";
    saveAppearance();
});
homePageURL.addEventListener("change", saveHomePage);
homePageURL.addEventListener("keydown", event => {
    if (event.key === "Enter") saveHomePage();
});

showMenuBar.addEventListener("change", () => {
    APPEARANCE.showMenuBar = showMenuBar.checked;
    saveAppearance();
});

showBookmarksBar.addEventListener("change", () => {
    APPEARANCE.showBookmarksBar = showBookmarksBar.value;
    saveAppearance();
});

interfaceTheme.addEventListener("change", () => {
    APPEARANCE.interfaceTheme = segmentedValue(interfaceTheme);
    saveAppearance();
});

colorTheme.addEventListener("change", () => {
    APPEARANCE.colorTheme = segmentedValue(colorTheme);
    saveAppearance();
});

websiteColorScheme.addEventListener("change", () => {
    APPEARANCE.websiteColorScheme = segmentedValue(websiteColorScheme);
    saveAppearance();
});

document.addEventListener("WebUIMessage", event => {
    if (event.detail.name === "loadFeatures") {
        loadFeatures(event.detail.data);
    } else if (event.detail.name === "loadSettings") {
        loadSettings(event.detail.data);
    }
});
