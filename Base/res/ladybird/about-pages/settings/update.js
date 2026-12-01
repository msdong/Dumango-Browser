const version = document.querySelector("#update-version");
const interval = document.querySelector("#update-interval");
const lastCheck = document.querySelector("#update-last-check");
const servicesNote = document.querySelector("#update-services-note");
const checkNow = document.querySelector("#update-check-now");

const dateFormat = new Intl.DateTimeFormat("de-DE", { dateStyle: "medium", timeStyle: "short" });

function showStatus(status) {
    version.textContent = status.version;
    interval.value = status.enabled ? String(status.intervalMinutes) : "0";
    // A value set by hand under Erweitert is shown as the nearest choice that is not longer.
    if (interval.selectedIndex < 0) {
        const choices = [...interval.options].map(option => Number(option.value)).filter(value => value > 0);
        const fitting = choices.filter(value => value <= status.intervalMinutes);
        interval.value = String(fitting.length ? Math.max(...fitting) : choices[0]);
    }
    lastCheck.textContent = status.lastCheck
        ? `Zuletzt gesucht: ${dateFormat.format(new Date(status.lastCheck))}`
        : "Noch nicht gesucht.";
    servicesNote.classList.toggle("hidden", status.servicesAllowed);
    if (!status.releaseBuild) {
        checkNow.disabled = true;
        interval.disabled = true;
        lastCheck.textContent = "Entwicklungsversionen suchen nicht nach Updates.";
    }
}

interval.addEventListener("change", () => {
    ladybird.sendMessage("setUpdateCheckInterval", Number(interval.value));
});

checkNow.addEventListener("click", () => {
    ladybird.sendMessage("checkForUpdatesNow");
    // The check counts once it has started; the dialog shows its result.
    setTimeout(() => ladybird.sendMessage("loadUpdateStatus"), 1500);
});

document.addEventListener("WebUILoaded", () => {
    ladybird.sendMessage("loadUpdateStatus");
});

document.addEventListener("WebUIMessage", event => {
    const { name, data } = event.detail;
    if (name === "updateStatus") {
        showStatus(data);
    } else if (name === "loadSettings") {
        ladybird.sendMessage("loadUpdateStatus");
    }
});
