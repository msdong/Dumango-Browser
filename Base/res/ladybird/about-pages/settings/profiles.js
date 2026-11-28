import { getByteFormatter } from "../../utils.js";

// The profiles of this installation: each has its own bookmarks, passwords, cookies and settings. A profile is opened
// in a window of its own; deleting one moves its folders to the system's trash after the user typed its name.

const list = document.querySelector("#profiles-list");
const form = document.querySelector("#profile-form");
const nameInput = document.querySelector("#profile-name");
const colorInput = document.querySelector("#profile-color");
const deleteDialog = document.querySelector("#profile-delete-dialog");
const deleteForm = document.querySelector("#profile-delete-form");
const deleteText = document.querySelector("#profile-delete-text");
const deleteConfirm = document.querySelector("#profile-delete-confirm");
const deleteSubmit = document.querySelector("#profile-delete-submit");

const byteFormatter = getByteFormatter(unit => ({ unitDisplay: unit === "byte" ? "long" : "short", maximumFractionDigits: 1 }));

let deleting = null;

function button(label, onClick, title) {
    const element = document.createElement("button");
    element.className = "secondary-button";
    element.type = "button";
    element.textContent = label;
    if (title) element.title = title;
    element.addEventListener("click", onClick);
    return element;
}

function badge(text) {
    const element = document.createElement("span");
    element.className = "profile-badge";
    element.textContent = text;
    return element;
}

function renderRow(profile) {
    const row = document.createElement("div");
    row.className = "dialog-list-item";
    row.setAttribute("role", "listitem");
    row.dataset.id = profile.id;

    const dot = document.createElement("span");
    dot.className = "profile-dot";
    dot.style.background = profile.color;
    dot.textContent = profile.name.charAt(0);
    dot.setAttribute("aria-hidden", "true");

    const label = document.createElement("div");
    label.className = "dialog-list-item-label";
    label.textContent = profile.name;
    const description = document.createElement("p");
    description.className = "description";
    description.textContent = byteFormatter.formatBytes(profile.size);
    label.appendChild(description);

    const actions = document.createElement("div");
    actions.className = "profile-actions";
    if (profile.isCurrent) actions.appendChild(badge("Dieses Fenster"));
    else if (profile.isRunning) actions.appendChild(badge("Geöffnet"));
    if (!profile.isCurrent) actions.appendChild(button("Öffnen", () => ladybird.sendMessage("openProfile", profile.id)));
    if (!profile.isDefault && !profile.isBanking) actions.appendChild(button("Bearbeiten", () => startEditing(row, profile)));
    if (!profile.isDefault && !profile.isBanking && !profile.isCurrent && !profile.isRunning)
        actions.appendChild(button("Löschen", () => startDeleting(profile)));

    row.append(dot, label, actions);
    return row;
}

function startEditing(row, profile) {
    const editor = document.createElement("form");
    editor.className = "dialog-list-item profile-form";
    const name = document.createElement("input");
    name.type = "text";
    name.maxLength = 64;
    name.required = true;
    name.value = profile.name;
    name.setAttribute("aria-label", "Name des Profils");
    const color = document.createElement("input");
    color.type = "color";
    color.value = profile.color;
    color.setAttribute("aria-label", "Farbe des Profils");
    const save = document.createElement("button");
    save.className = "primary-button";
    save.type = "submit";
    save.textContent = "Speichern";
    const cancel = button("Abbrechen", () => ladybird.sendMessage("loadProfiles"));
    editor.append(name, color, cancel, save);
    editor.addEventListener("submit", event => {
        event.preventDefault();
        ladybird.sendMessage("editProfile", { id: profile.id, name: name.value, color: color.value });
    });
    row.replaceWith(editor);
    name.focus();
}

function startDeleting(profile) {
    deleting = profile;
    deleteText.textContent = `Das Profil „${profile.name}“ mit seinen Lesezeichen, Passwörtern, Cookies und Einstellungen wird in den Papierkorb verschoben. Von dort lässt es sich wiederherstellen.`;
    deleteConfirm.value = "";
    deleteSubmit.disabled = true;
    deleteDialog.showModal();
    deleteConfirm.focus();
}

deleteConfirm.addEventListener("input", () => {
    deleteSubmit.disabled = !deleting || deleteConfirm.value.trim() !== deleting.name;
});

deleteForm.addEventListener("submit", event => {
    event.preventDefault();
    if (!deleting || deleteConfirm.value.trim() !== deleting.name) return;
    ladybird.sendMessage("deleteProfile", deleting.id);
    deleting = null;
    deleteDialog.close();
});

for (const id of ["#profile-delete-close", "#profile-delete-cancel"])
    document.querySelector(id).addEventListener("click", () => deleteDialog.close());

form.addEventListener("submit", event => {
    event.preventDefault();
    ladybird.sendMessage("createProfile", { name: nameInput.value, color: colorInput.value });
    nameInput.value = "";
});

document.addEventListener("WebUIMessage", event => {
    if (event.detail.name !== "profiles") return;
    const data = event.detail.data;
    document.querySelector("#tab-button-profiles").hidden = !data.available;
    list.replaceChildren(...data.profiles.map(renderRow));
});

document.addEventListener("WebUILoaded", () => ladybird.sendMessage("loadProfiles"));
