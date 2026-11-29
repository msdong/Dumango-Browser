const addressesList = document.querySelector("#addresses-list");
const addressesCount = document.querySelector("#addresses-count");
const addressesHint = document.querySelector("#addresses-hint");
const addressForm = document.querySelector("#address-form");
const addressAdd = document.querySelector("#address-add");
const addressCancel = document.querySelector("#address-cancel");

const FIELDS = ["name", "organization", "street", "postalCode", "city", "country", "email", "telephone"];
const inputs = {
    name: document.querySelector("#address-name"),
    organization: document.querySelector("#address-organization"),
    street: document.querySelector("#address-street"),
    postalCode: document.querySelector("#address-postal-code"),
    city: document.querySelector("#address-city"),
    country: document.querySelector("#address-country"),
    email: document.querySelector("#address-email"),
    telephone: document.querySelector("#address-telephone"),
};

const icon = path =>
    `<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true">${path}</svg>`;
const EDIT_ICON = icon('<path d="M10.5 2.5l3 3L6 13H3v-3z" /><path d="M9 4l3 3" />');
const REMOVE_ICON = icon('<path d="M3 3l10 10M13 3L3 13" />');

let state = { addresses: [], locked: false };
// The address being edited, or "" for a new one, or null while the form is closed.
let editing = null;

function iconButton(html, title, onClick) {
    const button = document.createElement("button");
    button.className = "dialog-button";
    button.type = "button";
    button.title = title;
    button.setAttribute("aria-label", title);
    button.innerHTML = html;
    button.addEventListener("click", onClick);
    return button;
}

function summary(address) {
    return [address.street, [address.postalCode, address.city].filter(Boolean).join(" "), address.email].filter(Boolean).join(" · ");
}

function render() {
    addressesList.replaceChildren();
    addressesCount.textContent = state.addresses.length ? String(state.addresses.length) : "";
    addressAdd.hidden = state.locked || editing !== null;
    addressForm.hidden = editing === null;

    if (state.locked) {
        const element = document.createElement("div");
        element.className = "dialog-list-item-placeholder";
        element.textContent = "Die Adressen sind mit den Passwörtern gesperrt. Entsperre die Passwörter, um sie anzusehen.";
        addressesList.appendChild(element);
        return;
    }
    if (state.addresses.length === 0) {
        const element = document.createElement("div");
        element.className = "dialog-list-item-placeholder";
        element.textContent = "Noch keine Adressen.";
        addressesList.appendChild(element);
        return;
    }
    for (const address of state.addresses) {
        const item = document.createElement("div");
        item.className = "dialog-list-item";
        item.setAttribute("role", "listitem");
        const label = document.createElement("div");
        label.className = "dialog-list-item-label";
        const title = document.createElement("div");
        title.textContent = address.name || address.organization || address.street || "Adresse";
        const detail = document.createElement("div");
        detail.className = "description";
        detail.textContent = summary(address);
        label.append(title, detail);
        item.append(
            label,
            iconButton(EDIT_ICON, "Adresse bearbeiten", () => openForm(address)),
            iconButton(REMOVE_ICON, "Adresse löschen", () => ladybird.sendMessage("deleteAddress", address.id))
        );
        addressesList.appendChild(item);
    }
}

function openForm(address) {
    editing = address ? address.id : "";
    for (const field of FIELDS) inputs[field].value = address ? (address[field] ?? "") : "";
    addressesHint.textContent = "";
    render();
    inputs.name.focus();
}

function closeForm() {
    editing = null;
    for (const field of FIELDS) inputs[field].value = "";
    render();
}

addressAdd.addEventListener("click", () => openForm(null));
addressCancel.addEventListener("click", closeForm);

addressForm.addEventListener("submit", event => {
    event.preventDefault();
    const address = { id: editing ?? "" };
    for (const field of FIELDS) address[field] = inputs[field].value.trim();
    if (!address.name && !address.organization && !address.street) {
        addressesHint.textContent = "Bitte gib mindestens einen Namen, eine Firma oder eine Straße ein.";
        return;
    }
    ladybird.sendMessage("saveAddress", address);
});

document.addEventListener("WebUILoaded", () => ladybird.sendMessage("loadAddresses"));

document.addEventListener("WebUIMessage", event => {
    const { name, data } = event.detail;
    if (name === "addresses") {
        state = data;
        if (state.locked) editing = null;
        render();
    } else if (name === "addressSaved") {
        if (data.error) {
            addressesHint.textContent = data.error;
            return;
        }
        addressesHint.textContent = "Gespeichert.";
        closeForm();
    } else if (name === "passwords") {
        // NB: The addresses lock and unlock with the passwords.
        ladybird.sendMessage("loadAddresses");
    }
});
