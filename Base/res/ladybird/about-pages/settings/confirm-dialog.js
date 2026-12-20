// A short question in the settings' own dialog style, in place of the browser's plain confirm() box.
// Resolves to true only when the action button is pressed.

let dialog = null;

function build() {
    dialog = document.createElement("dialog");
    dialog.id = "confirm-dialog";
    dialog.setAttribute("closedby", "any");
    dialog.setAttribute("aria-labelledby", "confirm-dialog-title");
    dialog.setAttribute("aria-describedby", "confirm-dialog-text");
    dialog.innerHTML = `
        <div class="dialog-header">
            <h3 id="confirm-dialog-title" class="dialog-title"></h3>
        </div>
        <div class="dialog-body">
            <p id="confirm-dialog-text" class="description"></p>
        </div>
        <div class="dialog-footer">
            <button class="secondary-button" type="button" value="cancel">Abbrechen</button>
            <button class="primary-button" type="button" value="confirm"></button>
        </div>`;
    document.body.appendChild(dialog);
}

export function confirmDialog({ title, text = "", action, danger = true }) {
    if (!dialog) {
        build();
    }

    dialog.querySelector("#confirm-dialog-title").textContent = title;
    dialog.querySelector("#confirm-dialog-text").textContent = text;
    const confirmButton = dialog.querySelector('button[value="confirm"]');
    const cancelButton = dialog.querySelector('button[value="cancel"]');
    confirmButton.textContent = action;
    confirmButton.classList.toggle("danger-button", danger);
    dialog.classList.toggle("confirm-neutral", !danger);

    return new Promise(resolve => {
        let confirmed = false;
        const onConfirm = () => {
            confirmed = true;
            dialog.close();
        };
        const onCancel = () => dialog.close();

        confirmButton.addEventListener("click", onConfirm);
        cancelButton.addEventListener("click", onCancel);
        dialog.addEventListener(
            "close",
            () => {
                confirmButton.removeEventListener("click", onConfirm);
                cancelButton.removeEventListener("click", onCancel);
                resolve(confirmed);
            },
            { once: true }
        );

        dialog.showModal();
        // Destructive actions start on the safe choice.
        (danger ? cancelButton : confirmButton).focus();
    });
}
