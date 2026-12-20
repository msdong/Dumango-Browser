import { getByteFormatter } from "../../utils.js";
import { registerDialogDeepLink } from "./dialog-deep-link.js";

const byteFormatter = getByteFormatter(unit => {
    return {
        unitDisplay: unit === "byte" ? "long" : "short",
        maximumFractionDigits: 1,
    };
});

const browsingDataSettings = document.querySelector("#browsing-data-settings");
const browsingDataSettingsClose = document.querySelector("#browsing-data-settings-close");
const browsingDataSettingsDialog = document.querySelector("#browsing-data-settings-dialog");
const browsingDataTotalSize = document.querySelector("#browsing-data-total-size");

const clearBrowsingDataCachedFiles = document.querySelector("#clear-browsing-data-cached-files");
const clearBrowsingDataCachedFilesSize = document.querySelector("#clear-browsing-data-cached-files-size");
const clearBrowsingDataDownloadHistory = document.querySelector("#clear-browsing-data-download-history");
const clearBrowsingDataHistory = document.querySelector("#clear-browsing-data-history");
const clearBrowsingDataRemoveData = document.querySelector("#clear-browsing-data-remove-data");
const clearBrowsingDataSiteData = document.querySelector("#clear-browsing-data-site-data");
const clearBrowsingDataSiteDataSize = document.querySelector("#clear-browsing-data-site-data-size");
const clearBrowsingDataTimeRange = document.querySelector("#clear-browsing-data-time-range");

const globalPrivacyControlToggle = document.querySelector("#global-privacy-control-toggle");
const blockPopUpsToggle = document.querySelector("#block-pop-ups-toggle");
const fingerprintingProtectionToggle = document.querySelector("#fingerprinting-protection-toggle");
const webrtcRelayOnlyToggle = document.querySelector("#webrtc-relay-only-toggle");
const httpsOnlyModeToggle = document.querySelector("#https-only-mode-toggle");
const bankingWindowHintGroup = document.querySelector("#banking-window-hint-group");
const bankingWindowHintToggle = document.querySelector("#banking-window-hint-toggle");

function loadSettings(settings) {
    if (Object.hasOwn(settings, "fingerprintingProtection"))
        fingerprintingProtectionToggle.checked = settings.fingerprintingProtection !== false;
    if (Object.hasOwn(settings, "webrtcRelayOnly")) webrtcRelayOnlyToggle.checked = settings.webrtcRelayOnly === true;
    if (Object.hasOwn(settings, "bankingWindowHint")) bankingWindowHintToggle.checked = settings.bankingWindowHint === true;
    const httpsOnlyMode = settings.configVariableDefinitions?.find(
        candidate => candidate.name === "security.https_only_mode"
    );
    if (httpsOnlyMode) {
        httpsOnlyModeToggle.checked = httpsOnlyMode.value;
    }

    if (Object.hasOwn(settings, "globalPrivacyControl")) {
        globalPrivacyControlToggle.checked = settings.globalPrivacyControl;
    }
    blockPopUpsToggle.checked = settings.content?.blockPopUps !== false;
}

function updateBrowsingDataSizes(sizes) {
    const totalSize = sizes.totalCacheSize + sizes.totalSiteDataSize;

    browsingDataTotalSize.innerText = `Deine Browserdaten belegen derzeit ${byteFormatter.formatBytes(totalSize)} Speicherplatz`;

    clearBrowsingDataCachedFilesSize.innerText = ` (${byteFormatter.formatBytes(sizes.cacheSizeSinceRequestedTime)} entfernen)`;
    clearBrowsingDataSiteDataSize.innerText = ` (${byteFormatter.formatBytes(sizes.siteDataSizeSinceRequestedTime)} entfernen)`;
}

function computeTimeRange() {
    const now = Temporal.Now.zonedDateTimeISO();

    switch (clearBrowsingDataTimeRange.value) {
        case "lastHour":
            return now.subtract({ hours: 1 });
        case "last4Hours":
            return now.subtract({ hours: 4 });
        case "today":
            return now.startOfDay();
        case "all":
            return null;
        default:
            console.error(`Unrecognized time range: ${clearBrowsingDataTimeRange.value}`);
            return now;
    }
}

function estimateBrowsingDataSizes() {
    const since = computeTimeRange();

    ladybird.sendMessage("estimateBrowsingDataSizes", {
        since: since?.epochMilliseconds,
    });
}

registerDialogDeepLink({
    hash: "clearBrowsingData",
    tab: "privacy",
    dialog: browsingDataSettingsDialog,
    onOpen: estimateBrowsingDataSizes,
});

browsingDataSettings.addEventListener("click", () => {
    location.hash = "clearBrowsingData";
});

browsingDataSettingsClose.addEventListener("click", () => {
    browsingDataSettingsDialog.close();
});

document.querySelector("#clear-browsing-data-cancel").addEventListener("click", () => {
    browsingDataSettingsDialog.close();
});

clearBrowsingDataTimeRange.addEventListener("change", () => {
    estimateBrowsingDataSizes();
});

function setRemoveDataEnabledState() {
    clearBrowsingDataRemoveData.disabled =
        !clearBrowsingDataCachedFiles.checked &&
        !clearBrowsingDataHistory.checked &&
        !clearBrowsingDataDownloadHistory.checked &&
        !clearBrowsingDataSiteData.checked;
}

clearBrowsingDataCachedFiles.addEventListener("change", setRemoveDataEnabledState);
clearBrowsingDataHistory.addEventListener("change", setRemoveDataEnabledState);
clearBrowsingDataDownloadHistory.addEventListener("change", setRemoveDataEnabledState);
clearBrowsingDataSiteData.addEventListener("change", setRemoveDataEnabledState);

clearBrowsingDataRemoveData.addEventListener("click", () => {
    const since = computeTimeRange();

    ladybird.sendMessage("clearBrowsingData", {
        since: since?.epochMilliseconds,
        cachedFiles: clearBrowsingDataCachedFiles.checked,
        history: clearBrowsingDataHistory.checked,
        downloadHistory: clearBrowsingDataDownloadHistory.checked,
        siteData: clearBrowsingDataSiteData.checked,
    });

    browsingDataSettingsDialog.close();
});

httpsOnlyModeToggle.addEventListener("change", () => {
    ladybird.sendMessage("setConfigVariable", {
        name: "security.https_only_mode",
        value: httpsOnlyModeToggle.checked,
    });
});

bankingWindowHintToggle.addEventListener("change", () => {
    ladybird.sendMessage("setBankingWindowHint", bankingWindowHintToggle.checked);
});

fingerprintingProtectionToggle.addEventListener("change", () => {
    ladybird.sendMessage("setFingerprintingProtection", fingerprintingProtectionToggle.checked);
});

webrtcRelayOnlyToggle.addEventListener("change", () => {
    ladybird.sendMessage("setWebRTCRelayOnly", webrtcRelayOnlyToggle.checked);
});

globalPrivacyControlToggle.addEventListener("change", () => {
    ladybird.sendMessage("setGlobalPrivacyControl", globalPrivacyControlToggle.checked);
});

blockPopUpsToggle.addEventListener("change", () => {
    ladybird.sendMessage("setBlockPopUps", blockPopUpsToggle.checked);
});

document.addEventListener("WebUILoaded", estimateBrowsingDataSizes);

document.addEventListener("WebUIMessage", event => {
    if (event.detail.name === "loadFeatures") bankingWindowHintGroup.classList.toggle("hidden", !event.detail.data.bankingWindow);
    if (event.detail.name === "loadSettings") {
        loadSettings(event.detail.data);
    } else if (event.detail.name === "estimatedBrowsingDataSizes") {
        updateBrowsingDataSizes(event.detail.data);
    } else if (event.detail.name === "clearedBrowsingData") {
        estimateBrowsingDataSizes();
    }
});
