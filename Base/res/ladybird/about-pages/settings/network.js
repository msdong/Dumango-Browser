const customDnsSettings = document.querySelector("#custom-dns-settings");
const dnsForciblyEnabled = document.querySelector("#dns-forcibly-enabled");
const dnsProxyNote = document.querySelector("#dns-proxy-note");

const dnsUpstream = document.querySelector("#dns-upstream");
const dnsType = document.querySelector("#dns-type");
const dnsServer = document.querySelector("#dns-server");
const dnsPort = document.querySelector("#dns-port");
const dnssecToggle = document.querySelector("#dnssec-toggle");
const dnsPath = document.querySelector("#dns-path");
const dnsPathRow = document.querySelector("#dns-path-row");

// Servers that answer over HTTPS, so the names the browser looks up stay private on the way.
const DNS_OVER_HTTPS_PROVIDERS = {
    cloudflare: { server: "cloudflare-dns.com", path: "/dns-query" },
    quad9: { server: "dns.quad9.net", path: "/dns-query" },
    mullvad: { server: "dns.mullvad.net", path: "/dns-query" },
};

function dnsOverHttpsProvider(settings) {
    if (settings.mode !== "custom" || settings.type !== "https" || settings.port !== 443) return null;
    for (const [name, provider] of Object.entries(DNS_OVER_HTTPS_PROVIDERS)) {
        if (provider.server === settings.server && provider.path === settings.path) return name;
    }
    return null;
}

function defaultDnsPort(type) {
    return type === "https" ? "443" : type === "tls" ? "853" : "53";
}

let DNS_SETTINGS = {};

function loadSettings(settings) {
    if (!Object.hasOwn(settings, "dnsSettings")) {
        return;
    }

    DNS_SETTINGS = settings.dnsSettings || {};
    loadDnsSettings();
}

function loadDnsSettings() {
    dnsUpstream.value = dnsOverHttpsProvider(DNS_SETTINGS) ?? (DNS_SETTINGS.mode || "system");

    if (dnsUpstream.value === "custom") {
        dnsType.value = DNS_SETTINGS.type;
        dnsServer.value = DNS_SETTINGS.server;
        dnsPort.value = DNS_SETTINGS.port;
        dnsPath.value = DNS_SETTINGS.path ?? "/dns-query";
        dnssecToggle.checked = DNS_SETTINGS.dnssec;
        dnsPathRow.classList.toggle("hidden", dnsType.value !== "https");

        customDnsSettings.classList.remove("hidden");
    } else {
        dnsType.value = "udp";
        dnsServer.value = "";
        dnsPort.value = "53";
        dnsPath.value = "/dns-query";
        dnssecToggle.checked = false;

        customDnsSettings.classList.add("hidden");
    }

    if (DNS_SETTINGS.forciblyEnabled) {
        dnsForciblyEnabled.classList.remove("hidden");

        dnsUpstream.disabled = true;
        dnsType.disabled = true;
        dnsServer.disabled = true;
        dnsPort.disabled = true;
        dnsPath.disabled = true;
        dnssecToggle.disabled = true;
    } else {
        dnsForciblyEnabled.classList.add("hidden");

        dnsUpstream.disabled = false;
        dnsType.disabled = false;
        dnsServer.disabled = false;
        dnsPort.disabled = false;
        dnsPath.disabled = false;
        dnssecToggle.disabled = false;
    }

    const proxy = DNS_SETTINGS.proxy;

    if (proxy) {
        dnsProxyNote.textContent = proxy.resolvesAllHostnames
            ? `Der Proxy unter ${proxy.server} löst Hostnamen selbst auf. Diese Einstellungen gelten daher nicht für Webanfragen, und DNSSEC kann nicht validiert werden.`
            : `Der Proxy unter ${proxy.server} löst Hostnamen selbst auf. Diese Einstellungen gelten daher nicht für Anfragen über den Proxy, und DNSSEC kann dafür nicht validiert werden.`;
        dnsProxyNote.classList.remove("hidden");

        if (proxy.resolvesAllHostnames) {
            dnssecToggle.checked = false;
            dnssecToggle.disabled = true;
        }
    } else {
        dnsProxyNote.classList.add("hidden");
    }
}

dnsUpstream.addEventListener("change", () => {
    const provider = DNS_OVER_HTTPS_PROVIDERS[dnsUpstream.value];
    if (provider) {
        customDnsSettings.classList.add("hidden");
        ladybird.sendMessage("setDNSSettings", { mode: "custom", type: "https", server: provider.server, port: 443, path: provider.path, dnssec: false });
        return;
    }
    if (dnsUpstream.value === "custom") {
        customDnsSettings.classList.remove("hidden");

        if (dnsServer.value.length !== 0 && dnsPort.value.length !== 0) {
            updateDnsSettings();
        }
    } else {
        customDnsSettings.classList.add("hidden");
        ladybird.sendMessage("setDNSSettings", { mode: "system" });
    }
});

function updateDnsSettings() {
    if (dnsUpstream.value !== "custom") {
        return;
    }

    dnsPort.placeholder = defaultDnsPort(dnsType.value);
    dnsPathRow.classList.toggle("hidden", dnsType.value !== "https");

    if ((dnsPort.value || 0) === 0) {
        dnsPort.value = dnsPort.placeholder;
    }

    ladybird.sendMessage("setDNSSettings", {
        mode: "custom",
        type: dnsType.value,
        server: dnsServer.value,
        port: dnsPort.value | 0,
        path: dnsPath.value || "/dns-query",
        // Keep the saved DNSSEC setting while the proxy makes it inapplicable.
        dnssec: DNS_SETTINGS.proxy?.resolvesAllHostnames ? !!DNS_SETTINGS.dnssec : dnssecToggle.checked,
    });
}

dnsServer.addEventListener("change", updateDnsSettings);
dnsPort.addEventListener("change", updateDnsSettings);
dnsType.addEventListener("change", () => {
    // The port of the old type would not fit the new one.
    dnsPort.value = defaultDnsPort(dnsType.value);
    updateDnsSettings();
});
dnsPath.addEventListener("change", updateDnsSettings);
dnssecToggle.addEventListener("change", updateDnsSettings);

document.addEventListener("WebUIMessage", event => {
    if (event.detail.name === "loadSettings") {
        loadSettings(event.detail.data);
    }
});
