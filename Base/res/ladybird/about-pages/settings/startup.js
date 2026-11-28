const restorePreviousSession = document.querySelector("#restore-previous-session");
const newTabPageURL = document.querySelector("#new-tab-page-url");
const newTabPageURLReset = document.querySelector("#new-tab-page-url-reset");
const defaultBrowserGroup = document.querySelector("#default-browser-group");
const defaultBrowserLabel = document.querySelector("#default-browser-label");
const defaultBrowserStatus = document.querySelector("#default-browser-status");
const makeDefaultBrowser = document.querySelector("#make-default-browser");
const timeZone = document.querySelector("#time-zone");

// The system's own time zone comes first, then every time zone the browser knows, by name.
timeZone.add(new Option("Zeitzone des Systems", "system"));
for (const zone of Intl.supportedValuesOf("timeZone")) timeZone.add(new Option(zone.replaceAll("_", " "), zone));

const DEFAULT_BROWSER_STATUS = {
    default: "Links aus anderen Apps werden in Dumango Browser geöffnet.",
    "not-default": "Links aus anderen Apps werden in einem anderen Browser geöffnet.",
    unavailable: "Dumango Browser kann den Standardbrowser auf diesem System weder ermitteln noch festlegen.",
};

let defaultBrowser;
// Why the last attempt to make Ladybird the default browser failed, which is shown in place of the status.
let defaultBrowserFailure = null;

const updateDefaultBrowser = () => {
    const canMakeDefault = defaultBrowser === "not-default";

    defaultBrowserGroup.classList.toggle("hidden", !defaultBrowser);
    defaultBrowserStatus.textContent = defaultBrowserFailure ?? DEFAULT_BROWSER_STATUS[defaultBrowser] ?? "";
    makeDefaultBrowser.classList.toggle("hidden", !canMakeDefault);

    // A control row is filled under the pointer, and a click anywhere on it reaches the control its label names. This
    // row is one only while there is something for the button to do.
    defaultBrowserGroup.classList.toggle("control-row", canMakeDefault);
    if (canMakeDefault) {
        defaultBrowserLabel.htmlFor = makeDefaultBrowser.id;
    } else {
        defaultBrowserLabel.removeAttribute("for");
    }
};

const loadSettings = settings => {
    if (Object.hasOwn(settings, "defaultBrowser")) {
        defaultBrowser = settings.defaultBrowser;
        defaultBrowserFailure = null;
        updateDefaultBrowser();
    }

    if (Object.hasOwn(settings, "restorePreviousSession")) {
        restorePreviousSession.checked = settings.restorePreviousSession === true;
    }

    if (Object.hasOwn(settings, "timeZone")) {
        if (![...timeZone.options].some(option => option.value === settings.timeZone))
            timeZone.add(new Option(settings.timeZone.replaceAll("_", " "), settings.timeZone));
        timeZone.value = settings.timeZone;
    }

    if (Object.hasOwn(settings, "defaultNewTabPageURL")) {
        newTabPageURLReset.classList.remove("hidden");
        newTabPageURL.placeholder = settings.defaultNewTabPageURL;
    }
    if (Object.hasOwn(settings, "newTabPageURL")) {
        newTabPageURL.classList.remove("error");
        newTabPageURL.value = settings.newTabPageURL;
    }
};

// The system may ask before it changes the default browser, so the button waits for its answer.
makeDefaultBrowser.addEventListener("click", () => {
    makeDefaultBrowser.disabled = true;
    defaultBrowserFailure = null;
    updateDefaultBrowser();

    ladybird.sendMessage("makeDefaultBrowser");
});

restorePreviousSession.addEventListener("change", () => {
    ladybird.sendMessage("setRestorePreviousSession", restorePreviousSession.checked);
});

timeZone.addEventListener("change", () => {
    ladybird.sendMessage("setTimeZone", timeZone.value);
});

newTabPageURL.addEventListener("change", () => {
    newTabPageURL.classList.remove("success");
    newTabPageURL.classList.remove("error");

    newTabPageURL.value = ensureURLHasScheme(newTabPageURL.value);

    if (!containsValidURL(newTabPageURL)) {
        newTabPageURL.classList.add("error");
        return;
    }

    ladybird.sendMessage("setNewTabPageURL", newTabPageURL.value);
    newTabPageURL.classList.add("success");

    setTimeout(() => {
        newTabPageURL.classList.remove("success");
    }, 1000);
});

newTabPageURLReset.addEventListener("click", () => {
    newTabPageURL.value = newTabPageURL.placeholder;
    newTabPageURL.dispatchEvent(new Event("change"));
});

document.addEventListener("WebUIMessage", event => {
    if (event.detail.name === "loadSettings") {
        loadSettings(event.detail.data);
    } else if (event.detail.name === "defaultBrowserResult") {
        makeDefaultBrowser.disabled = false;
        defaultBrowserFailure = event.detail.data;
        updateDefaultBrowser();
    }
});
