const serviceWorkersToggle = document.querySelector("#service-workers-toggle");

serviceWorkersToggle.addEventListener("change", () => {
    ladybird.sendMessage("setServiceWorkers", serviceWorkersToggle.checked);
});

const identifyAsLadybirdToggle = document.querySelector("#identify-as-ladybird-toggle");
identifyAsLadybirdToggle.addEventListener("change", () => {
    ladybird.sendMessage("setIdentifyAsLadybird", identifyAsLadybirdToggle.checked);
});

document.addEventListener("WebUIMessage", event => {
    if (event.detail.name === "loadSettings" && Object.hasOwn(event.detail.data, "serviceWorkers"))
        serviceWorkersToggle.checked = event.detail.data.serviceWorkers === true;
    if (event.detail.name === "loadSettings" && Object.hasOwn(event.detail.data, "identifyAsLadybird"))
        identifyAsLadybirdToggle.checked = event.detail.data.identifyAsLadybird === true;
});

const configFilter = document.querySelector("#config-filter");
const configList = document.querySelector("#config-list");

const CONFIG_VARIABLES = new Map();

function sendConfigVariableValue(variable, value) {
    ladybird.sendMessage("setConfigVariable", {
        name: variable.name,
        value,
    });
}

function createControl(variable) {
    const type = variable.type === "array" && variable.elementType === "string" ? "textarea" : "input";
    const input = document.createElement(type);
    input.id = variable.name;
    // NB: Configuration values are names, numbers and addresses, not words to check the spelling of.
    input.spellcheck = false;

    if (variable.type === "boolean") {
        input.type = "checkbox";
        input.switch = true;
        input.checked = !!variable.value;
        input.addEventListener("change", () => {
            sendConfigVariableValue(variable, input.checked);
        });

        return input;
    }

    if (type === "textarea") {
        input.rows = 3;
        input.value = Array.isArray(variable.value) ? variable.value.join("\n") : "";
        input.addEventListener("change", () => {
            const value = input.value
                .split(/\r?\n/)
                .map(entry => entry.trim())
                .filter(entry => entry.length !== 0);

            sendConfigVariableValue(variable, value);
        });

        return input;
    }

    input.value = variable.value ?? "";

    if (variable.type === "number") {
        input.type = "number";
        input.step = "any";
        if (variable.name === "network.http_cache.maximum_size_mb") {
            // 0 stands for the automatic size.
            input.min = "0";
            input.step = "1";
        }
        input.addEventListener("change", () => {
            const value = Number.parseFloat(input.value);
            if (!Number.isNaN(value)) {
                sendConfigVariableValue(variable, value);
            }
        });
    } else {
        input.type = "text";
        input.addEventListener("change", () => {
            sendConfigVariableValue(variable, input.value);
        });
    }

    return input;
}

function createRow(variable) {
    const row = document.createElement("div");
    row.classList.add("card-group");
    row.classList.add("config-row");
    row.classList.add("inline-container");
    row.classList.add("control-row");
    row.dataset.filterText = `${variable.title} ${variable.description}`.toLowerCase();

    const title = document.createElement("p");
    title.textContent = variable.title;

    // The first sentence says what the setting does; the rest waits behind "Mehr erfahren", so the list stays short.
    const text = variable.hint ? `${variable.description} ${variable.hint}` : variable.description;
    const [summaryText, ...rest] = text.split(/(?<=[.!?])\s+(?=[A-ZÄÖÜ0-9])/);

    const description = document.createElement("p");
    description.classList.add("description");
    description.textContent = summaryText;

    const label = document.createElement("label");
    label.htmlFor = variable.name;
    label.append(title, description);

    row.append(label, createControl(variable));
    if (rest.length !== 0) {
        const details = document.createElement("details");
        details.classList.add("more-info");
        const summary = document.createElement("summary");
        summary.textContent = "Mehr erfahren";
        const more = document.createElement("p");
        more.textContent = rest.join(" ");
        details.append(summary, more);
        row.append(details);
    }
    return row;
}

function applyFilter() {
    const filter = configFilter.value.trim().toLowerCase();

    document.querySelectorAll(".config-row").forEach(row => {
        row.classList.toggle("hidden", filter.length !== 0 && !row.dataset.filterText.includes(filter));
    });
}

function loadConfigVariables(settings) {
    if (!Object.hasOwn(settings, "configVariableDefinitions")) {
        return;
    }

    const configVariables = settings.configVariableDefinitions || [];
    configVariables.forEach(variable => {
        // These have their own switches on the Feedback and the Privacy tab.
        if (variable.name === "ui.toolbar.show_feedback_button" || variable.name === "security.https_only_mode") {
            return;
        }

        const previous = CONFIG_VARIABLES.get(variable.name);
        if (previous && JSON.stringify(previous.value) === JSON.stringify(variable.value)) {
            return;
        }

        CONFIG_VARIABLES.set(variable.name, variable);

        const row = createRow(variable);
        const existing = document.getElementById(variable.name)?.closest(".config-row");
        if (existing) {
            existing.replaceWith(row);
        } else {
            configList.append(row);
        }
    });

    applyFilter();
}

configFilter.addEventListener("input", applyFilter);

document.addEventListener("WebUIMessage", event => {
    if (event.detail.name === "loadSettings") {
        loadConfigVariables(event.detail.data);
    }
});
