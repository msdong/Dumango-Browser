// The banking window keeps to the sites of the user's banks, which the user can take off the list here. The category
// shows only in the banking window.

const category = document.querySelector("#tab-button-banking");
const list = document.querySelector("#banking-sites");

const REMOVE_ICON =
    '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="2" aria-hidden="true"><path d="M3 3l10 10M13 3L3 13" /></svg>';

function render(data) {
    category.hidden = !data.banking;
    list.replaceChildren();
    if (data.sites.length === 0) {
        const placeholder = document.createElement("div");
        placeholder.className = "dialog-list-item-placeholder";
        placeholder.textContent = "Noch keine Bank gespeichert. Öffne die Website deiner Bank und wähle „Als Bank speichern“.";
        list.appendChild(placeholder);
        return;
    }
    for (const site of data.sites) {
        const row = document.createElement("div");
        row.className = "dialog-list-item";
        const label = document.createElement("span");
        label.className = "dialog-list-item-label";
        label.textContent = site;
        const remove = document.createElement("button");
        remove.className = "dialog-button";
        remove.innerHTML = REMOVE_ICON;
        remove.title = "Entfernen";
        remove.setAttribute("aria-label", `${site} entfernen`);
        remove.addEventListener("click", () => ladybird.sendMessage("removeBankingSite", site));
        row.append(label, remove);
        list.appendChild(row);
    }
}

document.addEventListener("WebUIMessage", event => {
    if (event.detail.name === "bankingSites") render(event.detail.data);
});

document.addEventListener("WebUILoaded", () => ladybird.sendMessage("loadBankingSites"));
