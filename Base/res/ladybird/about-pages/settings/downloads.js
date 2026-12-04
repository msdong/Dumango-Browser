const directory = document.querySelector("#download-directory");
const change = document.querySelector("#download-directory-change");
const reset = document.querySelector("#download-directory-reset");
const problem = document.querySelector("#download-directory-problem");
const askWhereToSave = document.querySelector("#ask-where-to-save-downloads");

function showSettings(settings) {
    directory.textContent = settings.isDefault ? `${settings.directory} (Standard)` : settings.directory;
    reset.hidden = settings.isDefault && !settings.chosenUnavailable;
    askWhereToSave.checked = settings.askWhereToSave;

    // A problem with the folder just picked comes first; a chosen folder that is gone is a lasting note.
    if (settings.problem) {
        problem.textContent = settings.problem;
    } else if (settings.chosenUnavailable) {
        problem.textContent = `Der gewählte Ordner ${settings.chosenDirectory} ist nicht erreichbar. Downloads landen so lange im Standardordner.`;
    } else {
        problem.textContent = "";
    }
    problem.hidden = problem.textContent.length === 0;
}

// The page only asks for the browser's folder dialog: the folder itself never comes from here.
change.addEventListener("click", () => {
    ladybird.sendMessage("chooseDownloadDirectory");
});

reset.addEventListener("click", () => {
    ladybird.sendMessage("resetDownloadDirectory");
});

askWhereToSave.addEventListener("change", () => {
    ladybird.sendMessage("setAskWhereToSaveDownloads", askWhereToSave.checked);
});

document.addEventListener("WebUILoaded", () => {
    ladybird.sendMessage("loadDownloadSettings");
});

document.addEventListener("WebUIMessage", event => {
    const { name, data } = event.detail;
    if (name === "downloadSettings") {
        showSettings(data);
    } else if (name === "loadSettings") {
        ladybird.sendMessage("loadDownloadSettings");
    }
});
