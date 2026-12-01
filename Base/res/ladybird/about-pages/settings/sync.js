const setupCard = document.querySelector("#sync-setup");
const activeCard = document.querySelector("#sync-active");
const offCard = document.querySelector("#sync-off-card");
const mode = document.querySelector("#sync-mode");
const folderFields = document.querySelector("#sync-folder-fields");
const webdavFields = document.querySelector("#sync-webdav-fields");
const folder = document.querySelector("#sync-folder");
const chooseFolder = document.querySelector("#sync-choose-folder");
const webdavUrl = document.querySelector("#sync-webdav-url");
const webdavUsername = document.querySelector("#sync-webdav-username");
const webdavPassword = document.querySelector("#sync-webdav-password");
const syncPassword = document.querySelector("#sync-password");
const syncPasswordRepeat = document.querySelector("#sync-password-repeat");
const syncPasswordRepeatField = document.querySelector("#sync-password-repeat-field");
const deviceName = document.querySelector("#sync-device-name");
const setUp = document.querySelector("#sync-set-up");
const setupMessage = document.querySelector("#sync-setup-message");
const target = document.querySelector("#sync-target");
const state = document.querySelector("#sync-state");
const devices = document.querySelector("#sync-devices");
const syncNow = document.querySelector("#sync-now");
const turnOff = document.querySelector("#sync-turn-off");
const collections = document.querySelector("#sync-collections");
const interval = document.querySelector("#sync-interval");

const dateFormat = new Intl.DateTimeFormat("de-DE", { dateStyle: "medium", timeStyle: "short" });

let status = null;
let refreshTimer = null;

function kind() {
    return document.querySelector('input[name="sync-kind"]:checked').value;
}

function chosenCollections() {
    const chosen = {};
    for (const box of collections.querySelectorAll('input[type="checkbox"]')) {
        chosen[box.value] = box.checked;
    }
    return chosen;
}

function showMode() {
    const isFolder = mode.value === "folder";
    folderFields.hidden = !isFolder;
    webdavFields.hidden = isFolder;
}

function showKind() {
    syncPasswordRepeatField.hidden = kind() !== "new";
}

function showMessage(element, text, isError) {
    element.textContent = text || "";
    element.classList.toggle("error", Boolean(isError));
}

function showStatus(newStatus) {
    status = newStatus;
    setupCard.hidden = status.enabled;
    activeCard.hidden = !status.enabled;
    offCard.hidden = !status.enabled;

    if (!deviceName.value || !status.enabled) {
        if (document.activeElement !== deviceName) {
            deviceName.value = status.deviceName;
        }
    }
    syncPassword.placeholder = `Mindestens ${status.minimumPasswordLength} Zeichen`;

    for (const box of collections.querySelectorAll('input[type="checkbox"]')) {
        box.checked = Boolean(status.collections[box.value]);
    }
    interval.value = String(status.intervalMinutes);
    if (interval.selectedIndex < 0) {
        interval.value = "15";
    }

    if (status.enabled) {
        target.textContent =
            status.mode === "webdav" ? `WebDAV: ${status.webdavUrl} (${status.webdavUsername})` : `Ordner: ${status.folder}`;
        syncNow.disabled = status.running;
        if (status.running) {
            showMessage(state, "Synchronisiert gerade …", false);
        } else if (status.lastError) {
            showMessage(state, status.lastError, true);
        } else if (status.lastSync) {
            showMessage(state, `Zuletzt synchronisiert: ${dateFormat.format(new Date(status.lastSync))}`, false);
        } else {
            showMessage(state, "Noch nicht synchronisiert.", false);
        }

        devices.replaceChildren();
        for (const device of status.devices) {
            const item = document.createElement("li");
            const when = device.written ? dateFormat.format(new Date(device.written)) : "unbekannt";
            item.textContent = device.thisDevice
                ? `${device.name} (dieses Gerät)`
                : `${device.name}, zuletzt ${when}`;
            devices.appendChild(item);
        }
        if (!status.devices.length) {
            const item = document.createElement("li");
            item.textContent = "Noch keine Geräte bekannt.";
            devices.appendChild(item);
        }
    }

    setUp.disabled = status.running;
    scheduleRefresh();
}

function scheduleRefresh() {
    clearTimeout(refreshTimer);
    const panel = document.querySelector("#tab-sync");
    if (!status || !status.enabled) {
        return;
    }
    // While a sync runs, its end is shown soon; otherwise the page looks again now and then.
    const delay = status.running ? 1000 : 30000;
    refreshTimer = setTimeout(() => {
        if (!panel.hidden || status.running) {
            ladybird.sendMessage("loadSyncStatus");
        } else {
            scheduleRefresh();
        }
    }, delay);
}

mode.addEventListener("change", showMode);
for (const radio of document.querySelectorAll('input[name="sync-kind"]')) {
    radio.addEventListener("change", showKind);
}

chooseFolder.addEventListener("click", () => {
    ladybird.sendMessage("chooseSyncFolder");
});

setUp.addEventListener("click", () => {
    const isNew = kind() === "new";
    if (syncPassword.value.length < status.minimumPasswordLength) {
        showMessage(setupMessage, `Das Sync-Passwort braucht mindestens ${status.minimumPasswordLength} Zeichen.`, true);
        syncPassword.focus();
        return;
    }
    if (isNew && syncPassword.value !== syncPasswordRepeat.value) {
        showMessage(setupMessage, "Die beiden Sync-Passwörter stimmen nicht überein.", true);
        syncPasswordRepeat.focus();
        return;
    }
    showMessage(setupMessage, "Wird eingerichtet …", false);
    setUp.disabled = true;
    ladybird.sendMessage("setUpSync", {
        mode: mode.value,
        folder: folder.value,
        url: webdavUrl.value,
        username: webdavUsername.value,
        password: webdavPassword.value,
        syncPassword: syncPassword.value,
        createNew: isNew,
        deviceName: deviceName.value,
        collections: chosenCollections(),
        intervalMinutes: Number(interval.value),
    });
});

syncNow.addEventListener("click", () => {
    syncNow.disabled = true;
    ladybird.sendMessage("syncNow");
});

turnOff.addEventListener("click", () => {
    ladybird.sendMessage("turnOffSync");
});

function sendOptions() {
    if (!status || !status.enabled) {
        return;
    }
    ladybird.sendMessage("changeSyncOptions", {
        collections: chosenCollections(),
        intervalMinutes: Number(interval.value),
        deviceName: deviceName.value,
    });
}

collections.addEventListener("change", sendOptions);
interval.addEventListener("change", sendOptions);
deviceName.addEventListener("change", sendOptions);

document.addEventListener("WebUILoaded", () => {
    showMode();
    showKind();
    ladybird.sendMessage("loadSyncStatus");
});

document.addEventListener("WebUIMessage", event => {
    const { name, data } = event.detail;
    if (name === "syncStatus") {
        showStatus(data);
    } else if (name === "syncSetUpResult") {
        if (data.ok) {
            syncPassword.value = "";
            syncPasswordRepeat.value = "";
            webdavPassword.value = "";
            showMessage(setupMessage, "", false);
        } else {
            showMessage(setupMessage, data.error, true);
            setUp.disabled = false;
        }
    } else if (name === "syncFolderChosen") {
        folder.value = data;
    }
});
