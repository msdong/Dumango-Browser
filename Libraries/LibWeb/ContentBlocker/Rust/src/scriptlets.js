/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Scriptlets that filter lists inject with `##+js(name, ...)`. They follow the names, aliases and arguments of the
// scriptlets of uBlock Origin, which the lists are written for, but are implemented here from scratch.
//
// Each resource starts with a header line:  //! <name> [aliases: a.js b.js] [deps: x.fn]
// A resource is a single function; the content blocker calls it with the arguments of the rule, all strings. Every
// scriptlet a page gets runs inside one function scope, so none of them adds a global.
//
// NB: Rules come from third-party lists. No argument is ever run as code, and the values a scriptlet may write are
//     limited to harmless constants.

//! dumango-safe.fn
function dumangoSafe() {
    if (dumangoSafe.cache) return dumangoSafe.cache;
    const self = globalThis;
    const safe = {
        Error: self.Error,
        Function_toString: self.Function.prototype.toString,
        JSON_parse: self.JSON.parse.bind(self.JSON),
        JSON_stringify: self.JSON.stringify.bind(self.JSON),
        Math_random: self.Math.random,
        Object_defineProperty: self.Object.defineProperty.bind(self.Object),
        Object_getOwnPropertyDescriptor: self.Object.getOwnPropertyDescriptor.bind(self.Object),
        Object_keys: self.Object.keys.bind(self.Object),
        Proxy: self.Proxy,
        Reflect_apply: self.Reflect.apply,
        RegExp: self.RegExp,
        RegExp_test: self.RegExp.prototype.test,
        String: self.String,
        addEventListener: self.EventTarget.prototype.addEventListener,
        // An empty pattern matches everything; `/.../flags` is a regular expression; anything else is literal text.
        patternToRegex(pattern, flags = "") {
            if (pattern === undefined || pattern === "") return /^/;
            const match = /^\/(.+)\/([gimsu]*)$/.exec(pattern);
            if (match !== null) {
                try {
                    return new safe.RegExp(match[1], match[2] || flags);
                } catch {
                    return /[^\s\S]/;
                }
            }
            return new safe.RegExp(pattern.replace(/[.*+?^${}()|[\]\\]/g, "\\$&"), flags);
        },
        // A pattern that starts with `!` matches what the rest does not.
        initPattern(pattern, flags = "") {
            let negate = false;
            if (typeof pattern === "string" && pattern.startsWith("!")) {
                negate = true;
                pattern = pattern.slice(1);
            }
            return { re: safe.patternToRegex(pattern, flags), negate, matchAll: pattern === undefined || pattern === "" };
        },
        testPattern(details, haystack) {
            if (details.matchAll) return true;
            return safe.Reflect_apply(safe.RegExp_test, details.re, [haystack]) !== details.negate;
        },
        stringOf(value) {
            if (typeof value === "function") {
                try {
                    return safe.Reflect_apply(safe.Function_toString, value, []);
                } catch {
                    return "";
                }
            }
            if (value !== null && typeof value === "object" && typeof value.handleEvent === "function")
                return safe.stringOf(value.handleEvent);
            try {
                return safe.String(value);
            } catch {
                return "";
            }
        },
        magic() {
            return safe.String.fromCharCode((Date.now() % 26) + 97) + Math.floor(safe.Math_random() * 982451653 + 982451653).toString(36);
        },
        // Errors that a scriptlet throws on purpose to stop a page script are not reported as page errors.
        swallowErrors(magic) {
            try {
                safe.Reflect_apply(safe.addEventListener, self, ["error", event => {
                    const message = event && (event.message || (event.error && event.error.message));
                    if (typeof message === "string" && message.includes(magic)) event.preventDefault();
                }, true]);
            } catch {}
        },
        // The constants a rule may set.
        constantFrom(raw, extraAllowed = false) {
            switch (raw) {
            case "undefined": return { value: undefined };
            case "false": return { value: false };
            case "true": return { value: true };
            case "null": return { value: null };
            case "''": case "emptyStr": case "": return { value: "" };
            case "[]": case "emptyArr": return { value: [] };
            case "{}": case "emptyObj": return { value: {} };
            case "noopFunc": return { value: function() {} };
            case "trueFunc": return { value: function() { return true; } };
            case "falseFunc": return { value: function() { return false; } };
            case "throwFunc": return { value: function() { throw new safe.Error(); } };
            case "noopCallbackFunc": return { value: function() { return function() {}; } };
            case "noopPromiseResolve": return { value: function() { return Promise.resolve(); } };
            case "noopPromiseReject": return { value: function() { return Promise.reject(); } };
            case "NaN": return { value: NaN };
            case "Infinity": return { value: Infinity };
            case "-Infinity": return { value: -Infinity };
            case "yes": case "no": case "on": case "off": case "accept": case "reject": case "accepted": case "rejected":
            case "allowed": case "denied": case "ok": case "OK":
                return extraAllowed ? { value: raw } : null;
            }
            if (/^-?\d+$/.test(raw)) {
                const number = parseInt(raw, 10);
                if (Math.abs(number) > 0x7fff) return null;
                return { value: number };
            }
            if (/^-?\d*\.\d+$/.test(raw)) return { value: parseFloat(raw) };
            return null;
        },
        // The values of the scriptlets that only trusted lists may use: a constant, `{"value": <JSON>}`, or text.
        trustedValueFrom(raw) {
            const constant = safe.constantFrom(raw, true);
            if (constant !== null) return constant;
            if (raw.startsWith("{") && raw.endsWith("}")) {
                try {
                    const parsed = safe.JSON_parse(raw);
                    if (parsed !== null && typeof parsed === "object" && "value" in parsed) return { value: parsed.value };
                } catch {}
            }
            return { value: raw };
        },
        onDocumentReady(callback) {
            if (document.readyState !== "loading") {
                callback();
                return;
            }
            safe.Reflect_apply(safe.addEventListener, document, ["DOMContentLoaded", () => callback(), { once: true }]);
        },
        // Calls `callback` now, once the document is parsed, and on later changes to the DOM, at most every 50 ms.
        observe(callback, keepWatching = true) {
            let timer;
            const run = () => {
                timer = undefined;
                try {
                    callback();
                } catch {}
            };
            run();
            safe.onDocumentReady(run);
            if (!keepWatching) return;
            const observer = new MutationObserver(() => {
                if (timer === undefined) timer = setTimeout(run, 50);
            });
            const start = () => observer.observe(document, { childList: true, subtree: true, attributes: true });
            if (document.documentElement) start();
            else safe.onDocumentReady(start);
        },
    };
    dumangoSafe.cache = safe;
    return safe;
}

//! dumango-options.fn
// The value of a named option among the trailing `name, value` arguments of a rule; empty where it is not given.
function dumangoOption(options, name) {
    for (let index = 0; index + 1 < options.length; index += 2) {
        if (options[index] === name) return options[index + 1];
    }
    return "";
}

//! dumango-chain.fn deps: dumango-safe.fn
// Calls `found(owner, property)` for the last part of a dotted chain of properties of `root`, once the objects along
// the way exist. Objects that do not exist yet are waited for with a setter.
function dumangoChain(root, chain, found) {
    const safe = dumangoSafe();
    const walk = (owner, rest) => {
        const dot = rest.indexOf(".");
        if (dot === -1) {
            found(owner, rest);
            return;
        }
        const property = rest.slice(0, dot);
        rest = rest.slice(dot + 1);
        let value;
        try {
            value = owner[property];
        } catch {
            return;
        }
        if (value instanceof Object || (typeof value === "object" && value !== null)) {
            walk(value, rest);
            return;
        }
        const descriptor = safe.Object_getOwnPropertyDescriptor(owner, property);
        if (descriptor && descriptor.configurable === false) return;
        if (descriptor && descriptor.set !== undefined && descriptor.set.dumangoChain) return;
        const setter = function(newValue) {
            value = newValue;
            if (newValue instanceof Object) walk(newValue, rest);
        };
        setter.dumangoChain = true;
        try {
            safe.Object_defineProperty(owner, property, { configurable: true, enumerable: true, get() { return value; }, set: setter });
        } catch {}
    };
    walk(root, chain);
}

//! dumango-define.fn deps: dumango-chain.fn
// Makes the last property of a dotted chain always read as `value`.
function dumangoDefineConstant(chain, value) {
    const safe = dumangoSafe();
    // A property of another type is not the one the rule is about, which would break the page.
    const mismatches = current => current !== undefined && current !== null && value !== undefined && value !== null
        && typeof current !== typeof value;
    dumangoChain(globalThis, chain, (owner, property) => {
        let current;
        try {
            current = owner[property];
        } catch {}
        if (mismatches(current)) return;
        const descriptor = safe.Object_getOwnPropertyDescriptor(owner, property);
        if (descriptor && descriptor.configurable === false) {
            if (descriptor.writable) {
                try {
                    owner[property] = value;
                } catch {}
            }
            return;
        }
        try {
            safe.Object_defineProperty(owner, property, {
                configurable: false,
                enumerable: descriptor ? descriptor.enumerable : true,
                get() { return value; },
                set() {},
            });
        } catch {}
    });
}

//! set-constant.js aliases: set.js deps: dumango-define.fn
function setConstant(chain = "", rawValue = "") {
    if (chain === "") return;
    const constant = dumangoSafe().constantFrom(rawValue);
    if (constant === null) return;
    dumangoDefineConstant(chain, constant.value);
}

//! trusted-set-constant.js trusted aliases: trusted-set.js deps: dumango-define.fn
function trustedSetConstant(chain = "", rawValue = "") {
    if (chain === "") return;
    const value = dumangoSafe().trustedValueFrom(rawValue);
    if (value === undefined) return;
    dumangoDefineConstant(chain, value.value);
}

//! abort-on-property-read.js aliases: aopr.js deps: dumango-chain.fn
function abortOnPropertyRead(chain = "") {
    if (chain === "") return;
    const safe = dumangoSafe();
    const magic = safe.magic();
    safe.swallowErrors(magic);
    const abort = function() { throw new ReferenceError(magic); };
    dumangoChain(globalThis, chain, (owner, property) => {
        const descriptor = safe.Object_getOwnPropertyDescriptor(owner, property);
        if (descriptor && (descriptor.get === abort || descriptor.configurable === false)) return;
        try {
            safe.Object_defineProperty(owner, property, { configurable: true, get: abort, set() {} });
        } catch {}
    });
}

//! abort-on-property-write.js aliases: aopw.js deps: dumango-chain.fn
function abortOnPropertyWrite(chain = "") {
    if (chain === "") return;
    const safe = dumangoSafe();
    const magic = safe.magic();
    safe.swallowErrors(magic);
    dumangoChain(globalThis, chain, (owner, property) => {
        const descriptor = safe.Object_getOwnPropertyDescriptor(owner, property);
        if (descriptor && descriptor.configurable === false) return;
        try {
            delete owner[property];
        } catch {}
        try {
            safe.Object_defineProperty(owner, property, { configurable: true, set() { throw new ReferenceError(magic); } });
        } catch {}
    });
}

//! abort-current-script.js aliases: acs.js abort-current-inline-script.js acis.js deps: dumango-chain.fn
function abortCurrentScript(chain = "", needle = "", context = "") {
    if (chain === "") return;
    const safe = dumangoSafe();
    const needlePattern = safe.initPattern(needle, "s");
    const contextPattern = safe.initPattern(context);
    const magic = safe.magic();
    safe.swallowErrors(magic);
    const textOf = script => {
        const text = script.textContent;
        if (text.trim() !== "") return text;
        const match = /^data:([^,]*),(.+)$/s.exec((script.src || "").trim());
        if (match === null) return "";
        try {
            return match[1].endsWith(";base64") ? atob(match[2]) : decodeURIComponent(match[2]);
        } catch {
            return "";
        }
    };
    const validate = () => {
        const script = document.currentScript;
        if (!(script instanceof HTMLScriptElement)) return;
        if (!contextPattern.matchAll && !safe.testPattern(contextPattern, script.src || "")) return;
        if (!needlePattern.matchAll && !safe.testPattern(needlePattern, textOf(script))) return;
        throw new ReferenceError(magic);
    };
    dumangoChain(globalThis, chain, (owner, property) => {
        let descriptor = safe.Object_getOwnPropertyDescriptor(owner, property);
        if (descriptor && descriptor.configurable === false) return;
        let value;
        if (!descriptor || typeof descriptor.get !== "function") {
            try {
                value = owner[property];
            } catch {}
            descriptor = undefined;
        }
        try {
            safe.Object_defineProperty(owner, property, {
                configurable: true,
                get() {
                    validate();
                    return descriptor ? descriptor.get.call(owner) : value;
                },
                set(newValue) {
                    validate();
                    if (descriptor) {
                        if (typeof descriptor.set === "function") descriptor.set.call(owner, newValue);
                    } else {
                        value = newValue;
                    }
                },
            });
        } catch {}
    });
}

//! abort-on-stack-trace.js aliases: aost.js deps: dumango-chain.fn
function abortOnStackTrace(chain = "", needle = "") {
    if (chain === "") return;
    const safe = dumangoSafe();
    const needlePattern = safe.initPattern(needle);
    const magic = safe.magic();
    safe.swallowErrors(magic);
    const validate = () => {
        let stack = "";
        try {
            stack = new safe.Error().stack || "";
        } catch {}
        // NB: The first line is this function's own frame.
        stack = stack.split("\n").slice(2).join("\n");
        if (safe.testPattern(needlePattern, stack)) throw new ReferenceError(magic);
    };
    dumangoChain(globalThis, chain, (owner, property) => {
        let descriptor = safe.Object_getOwnPropertyDescriptor(owner, property);
        if (descriptor && descriptor.configurable === false) return;
        let value;
        if (!descriptor || typeof descriptor.get !== "function") {
            try {
                value = owner[property];
            } catch {}
            descriptor = undefined;
        }
        try {
            safe.Object_defineProperty(owner, property, {
                configurable: true,
                get() {
                    validate();
                    return descriptor ? descriptor.get.call(owner) : value;
                },
                set(newValue) {
                    validate();
                    if (descriptor) {
                        if (typeof descriptor.set === "function") descriptor.set.call(owner, newValue);
                    } else {
                        value = newValue;
                    }
                },
            });
        } catch {}
    });
}

//! addEventListener-defuser.js aliases: aeld.js prevent-addEventListener.js deps: dumango-safe.fn
function preventAddEventListener(type = "", pattern = "") {
    const safe = dumangoSafe();
    const typePattern = safe.initPattern(type);
    const handlerPattern = safe.initPattern(pattern, "s");
    if (typePattern.matchAll && handlerPattern.matchAll) return;
    const prototype = EventTarget.prototype;
    prototype.addEventListener = new safe.Proxy(prototype.addEventListener, {
        apply(target, thisArg, args) {
            const eventType = safe.String(args[0]);
            if (safe.testPattern(typePattern, eventType) && safe.testPattern(handlerPattern, safe.stringOf(args[1])))
                return undefined;
            return safe.Reflect_apply(target, thisArg, args);
        },
    });
}

//! dumango-timer.fn deps: dumango-safe.fn
// Neutralizes the callbacks of a timer function whose code matches `needle` and whose delay matches `delay`.
function dumangoDefuseTimer(name, needle, delay) {
    const safe = dumangoSafe();
    const needlePattern = safe.initPattern(needle, "s");
    let delayNegated = false;
    if (delay.startsWith("!")) {
        delayNegated = true;
        delay = delay.slice(1);
    }
    const delayValue = delay === "" ? undefined : parseInt(delay, 10);
    if (needlePattern.matchAll && delayValue === undefined) return;
    globalThis[name] = new safe.Proxy(globalThis[name], {
        apply(target, thisArg, args) {
            let defuse = true;
            if (!needlePattern.matchAll) defuse = safe.testPattern(needlePattern, safe.stringOf(args[0]));
            if (defuse && delayValue !== undefined) defuse = (args[1] === delayValue || (args[1] === undefined && delayValue === 0)) !== delayNegated;
            if (defuse) args[0] = function() {};
            return safe.Reflect_apply(target, thisArg, args);
        },
    });
}

//! no-setTimeout-if.js aliases: nostif.js prevent-setTimeout.js setTimeout-defuser.js std.js deps: dumango-timer.fn
function noSetTimeoutIf(needle = "", delay = "") {
    dumangoDefuseTimer("setTimeout", needle, delay);
}

//! no-setInterval-if.js aliases: nosiif.js prevent-setInterval.js setInterval-defuser.js sid.js deps: dumango-timer.fn
function noSetIntervalIf(needle = "", delay = "") {
    dumangoDefuseTimer("setInterval", needle, delay);
}

//! dumango-boost.fn deps: dumango-safe.fn
function dumangoBoostTimer(name, needle, delay, boost) {
    const safe = dumangoSafe();
    const needlePattern = safe.initPattern(needle, "s");
    const delayValue = delay === "*" ? undefined : parseInt(delay || "1000", 10);
    let factor = parseFloat(boost || "0.05");
    if (isNaN(factor) || !isFinite(factor)) factor = 0.05;
    factor = Math.min(Math.max(factor, 0.001), 50);
    globalThis[name] = new safe.Proxy(globalThis[name], {
        apply(target, thisArg, args) {
            if (safe.testPattern(needlePattern, safe.stringOf(args[0])) && (delayValue === undefined || args[1] === delayValue))
                args[1] = (args[1] || 0) * factor;
            return safe.Reflect_apply(target, thisArg, args);
        },
    });
}

//! adjust-setTimeout.js aliases: nano-setTimeout-booster.js nano-stb.js deps: dumango-boost.fn
function adjustSetTimeout(needle = "", delay = "", boost = "") {
    dumangoBoostTimer("setTimeout", needle, delay, boost);
}

//! adjust-setInterval.js aliases: nano-setInterval-booster.js nano-sib.js deps: dumango-boost.fn
function adjustSetInterval(needle = "", delay = "", boost = "") {
    dumangoBoostTimer("setInterval", needle, delay, boost);
}

//! dumango-props.fn deps: dumango-safe.fn
// Parses `key:value key:value`, where a value alone is about the URL, into patterns; null when nothing is to match.
function dumangoRequestMatcher(propsToMatch) {
    const safe = dumangoSafe();
    if (propsToMatch === "") return null;
    const needles = [];
    for (const part of propsToMatch.split(/\s+/)) {
        if (part === "") continue;
        const colon = part.indexOf(":");
        let key = "url";
        let value = part;
        if (colon > 0 && /^[a-zA-Z]+$/.test(part.slice(0, colon))) {
            key = part.slice(0, colon);
            value = part.slice(colon + 1);
        }
        needles.push({ key, pattern: safe.initPattern(value) });
    }
    if (needles.length === 0) return null;
    return details => needles.every(({ key, pattern }) => {
        const value = details[key];
        return value !== undefined && safe.testPattern(pattern, safe.String(value));
    });
}

//! dumango-fetch.fn deps: dumango-props.fn
// The details of a call to `fetch` that rules match against, or null where they cannot be worked out.
function dumangoFetchDetails(args) {
    const safe = dumangoSafe();
    const details = { url: "", method: "GET" };
    try {
        const resource = args[0];
        if (resource instanceof Request) {
            details.url = resource.url;
            details.method = resource.method;
            details.mode = resource.mode;
            details.credentials = resource.credentials;
        } else {
            details.url = new URL(safe.String(resource), document.baseURI).href;
        }
        const init = args[1];
        if (init instanceof Object) {
            for (const key of ["method", "mode", "credentials", "cache", "redirect", "referrer", "referrerPolicy", "integrity", "body"]) {
                if (init[key] !== undefined) details[key] = init[key];
            }
        }
    } catch {
        return null;
    }
    return details;
}

// Answers the calls to `fetch` that match with `body` and no request at all.
function dumangoPreventFetch(propsToMatch, body, responseType) {
    const safe = dumangoSafe();
    const matches = dumangoRequestMatcher(propsToMatch);
    if (matches === null) return;
    const nativeFetch = globalThis.fetch;
    globalThis.fetch = new safe.Proxy(nativeFetch, {
        apply(target, thisArg, args) {
            const details = dumangoFetchDetails(args);
            if (details === null || !matches(details)) return safe.Reflect_apply(target, thisArg, args);
            const response = new Response(body, { status: 200, statusText: "OK", headers: { "Content-Length": safe.String(body.length) } });
            try {
                safe.Object_defineProperty(response, "url", { value: details.url });
                safe.Object_defineProperty(response, "type", { value: responseType === "opaque" || responseType === "cors" ? responseType : "basic" });
            } catch {}
            return Promise.resolve(response);
        },
    });
}

//! no-fetch-if.js aliases: prevent-fetch.js deps: dumango-fetch.fn
function noFetchIf(propsToMatch = "", responseBody = "", responseType = "") {
    let body;
    switch (responseBody) {
    case "": case "emptyStr": body = ""; break;
    case "emptyObj": body = "{}"; break;
    case "emptyArr": body = "[]"; break;
    case "true": body = dumangoSafe().magic(); break;
    default: return;
    }
    dumangoPreventFetch(propsToMatch, body, responseType);
}

//! trusted-prevent-fetch.js trusted deps: dumango-fetch.fn
function trustedPreventFetch(propsToMatch = "", responseBody = "", responseType = "") {
    let body = responseBody;
    switch (responseBody) {
    case "emptyStr": body = ""; break;
    case "emptyObj": body = "{}"; break;
    case "emptyArr": body = "[]"; break;
    case "true": body = dumangoSafe().magic(); break;
    }
    dumangoPreventFetch(propsToMatch, body, responseType);
}

//! dumango-xhr.fn deps: dumango-props.fn
// Answers the XMLHttpRequests that match with `responseText` and no request at all.
function dumangoPreventXhr(propsToMatch, responseText) {
    const safe = dumangoSafe();
    const matches = dumangoRequestMatcher(propsToMatch);
    if (matches === null) return;
    const blocked = new WeakMap();
    const NativeXHR = globalThis.XMLHttpRequest;
    const prototype = NativeXHR.prototype;
    const native = {
        open: prototype.open,
        send: prototype.send,
        abort: prototype.abort,
        getResponseHeader: prototype.getResponseHeader,
        getAllResponseHeaders: prototype.getAllResponseHeaders,
    };
    const getter = name => safe.Object_getOwnPropertyDescriptor(prototype, name);
    const nativeGetters = {};
    for (const name of ["readyState", "status", "statusText", "response", "responseText", "responseURL", "responseXML"]) {
        const descriptor = getter(name);
        if (descriptor && typeof descriptor.get === "function") nativeGetters[name] = descriptor.get;
    }
    prototype.open = function(method, url, ...rest) {
        let details;
        try {
            details = { method: safe.String(method).toUpperCase(), url: new URL(safe.String(url), document.baseURI).href };
        } catch {
            details = null;
        }
        if (details !== null && matches(details)) blocked.set(this, { url: details.url, readyState: 1 });
        else blocked.delete(this);
        return safe.Reflect_apply(native.open, this, [method, url, ...rest]);
    };
    prototype.send = function(...args) {
        const state = blocked.get(this);
        if (state === undefined) return safe.Reflect_apply(native.send, this, args);
        const xhr = this;
        setTimeout(() => {
            state.readyState = 4;
            for (const type of ["readystatechange", "load", "loadend"]) {
                try {
                    xhr.dispatchEvent(new Event(type));
                } catch {}
            }
        }, 1);
    };
    prototype.getResponseHeader = function(...args) {
        if (blocked.has(this)) return null;
        return safe.Reflect_apply(native.getResponseHeader, this, args);
    };
    prototype.getAllResponseHeaders = function(...args) {
        if (blocked.has(this)) return "";
        return safe.Reflect_apply(native.getAllResponseHeaders, this, args);
    };
    const fake = {
        readyState: state => state.readyState,
        status: state => (state.readyState === 4 ? 200 : 0),
        statusText: state => (state.readyState === 4 ? "OK" : ""),
        response: () => responseText,
        responseText: () => responseText,
        responseURL: state => state.url,
        responseXML: () => null,
    };
    for (const [name, nativeGetter] of Object.entries(nativeGetters)) {
        try {
            safe.Object_defineProperty(prototype, name, {
                configurable: true,
                enumerable: true,
                get() {
                    const state = blocked.get(this);
                    if (state !== undefined) return fake[name](state);
                    return safe.Reflect_apply(nativeGetter, this, []);
                },
            });
        } catch {}
    }
}

//! no-xhr-if.js aliases: prevent-xhr.js deps: dumango-xhr.fn
function noXhrIf(propsToMatch = "", directive = "") {
    dumangoPreventXhr(propsToMatch, directive === "true" ? dumangoSafe().magic() : "");
}

//! trusted-prevent-xhr.js trusted deps: dumango-xhr.fn
function trustedPreventXhr(propsToMatch = "", directive = "") {
    dumangoPreventXhr(propsToMatch, directive === "true" ? dumangoSafe().magic() : directive);
}

//! dumango-storage.fn deps: dumango-safe.fn
function dumangoSetStorageItem(storageName, key, rawValue) {
    const safe = dumangoSafe();
    if (key === "") return;
    let storage;
    try {
        storage = globalThis[storageName];
    } catch {
        return;
    }
    if (!storage) return;
    try {
        if (rawValue === "$remove$") {
            const pattern = /^\/.+\/[gimsu]*$/.test(key) ? safe.patternToRegex(key) : null;
            if (pattern === null) {
                storage.removeItem(key);
                return;
            }
            for (let index = storage.length - 1; index >= 0; --index) {
                const name = storage.key(index);
                if (name !== null && pattern.test(name)) storage.removeItem(name);
            }
            return;
        }
        const constant = safe.constantFrom(rawValue, true);
        if (constant === null) return;
        let value = constant.value;
        if (Array.isArray(value)) value = "[]";
        else if (value !== null && typeof value === "object") value = "{}";
        else if (typeof value === "function") return;
        storage.setItem(key, safe.String(value));
    } catch {}
}

//! set-local-storage-item.js deps: dumango-storage.fn
function setLocalStorageItem(key = "", value = "") {
    dumangoSetStorageItem("localStorage", key, value);
}

//! set-session-storage-item.js deps: dumango-storage.fn
function setSessionStorageItem(key = "", value = "") {
    dumangoSetStorageItem("sessionStorage", key, value);
}

//! set-cookie.js deps: dumango-safe.fn
function setCookie(name = "", value = "", path = "") {
    const safe = dumangoSafe();
    if (name === "" || /[;=\s]/.test(name)) return;
    const constant = safe.constantFrom(value, true);
    if (constant === null || typeof constant.value === "function" || (constant.value !== null && typeof constant.value === "object")) return;
    const cookieValue = encodeURIComponent(safe.String(constant.value));
    try {
        const existing = document.cookie.split(/\s*;\s*/).find(part => part.startsWith(name + "="));
        if (existing !== undefined && existing.slice(name.length + 1) === cookieValue) return;
        let cookie = `${name}=${cookieValue}`;
        if (path === "" || path === "/") cookie += "; path=/";
        document.cookie = cookie;
    } catch {}
}

//! cookie-remover.js aliases: remove-cookie.js deps: dumango-safe.fn
function cookieRemover(needle = "") {
    const safe = dumangoSafe();
    const pattern = safe.initPattern(needle);
    const remove = () => {
        let cookies;
        try {
            cookies = document.cookie.split(";");
        } catch {
            return;
        }
        const hostParts = location.hostname.split(".");
        for (const cookie of cookies) {
            const equals = cookie.indexOf("=");
            const name = (equals === -1 ? cookie : cookie.slice(0, equals)).trim();
            if (name === "" || !safe.testPattern(pattern, name)) continue;
            const expired = `${name}=; expires=Thu, 01 Jan 1970 00:00:00 GMT`;
            try {
                document.cookie = expired;
                document.cookie = `${expired}; path=/`;
                for (let index = 0; index < hostParts.length - 1; ++index) {
                    const domain = hostParts.slice(index).join(".");
                    document.cookie = `${expired}; path=/; domain=${domain}`;
                    document.cookie = `${expired}; path=/; domain=.${domain}`;
                }
            } catch {}
        }
    };
    remove();
    safe.Reflect_apply(safe.addEventListener, globalThis, ["beforeunload", remove]);
    safe.Reflect_apply(safe.addEventListener, document, ["visibilitychange", () => {
        if (document.visibilityState === "hidden") remove();
    }]);
}

//! dumango-attributes.fn deps: dumango-safe.fn
function dumangoEditElements(selector, behavior, edit) {
    const safe = dumangoSafe();
    const run = () => {
        let elements;
        try {
            elements = document.querySelectorAll(selector);
        } catch {
            return;
        }
        for (const element of elements) edit(element);
    };
    safe.observe(run, behavior.includes("stay"));
    if (behavior.includes("complete")) safe.Reflect_apply(safe.addEventListener, globalThis, ["load", run, { once: true }]);
}

//! remove-attr.js aliases: ra.js deps: dumango-attributes.fn
function removeAttr(attributes = "", selector = "", behavior = "") {
    const names = attributes.split(/\s*\|\s*/).filter(name => /^[^\s"'<>/=]+$/.test(name));
    if (names.length === 0) return;
    if (selector === "") selector = names.map(name => `[${CSS.escape(name)}]`).join(",");
    dumangoEditElements(selector, behavior, element => {
        for (const name of names) element.removeAttribute(name);
    });
}

//! remove-class.js aliases: rc.js deps: dumango-attributes.fn
function removeClass(classes = "", selector = "", behavior = "") {
    const names = classes.split(/\s*\|\s*/).filter(name => name !== "");
    if (names.length === 0) return;
    if (selector === "") selector = names.map(name => `.${CSS.escape(name)}`).join(",");
    dumangoEditElements(selector, behavior, element => {
        element.classList.remove(...names);
    });
}

//! set-attr.js deps: dumango-attributes.fn
function setAttr(selector = "", attribute = "", value = "") {
    if (selector === "" || !/^[a-zA-Z][\w-]*$/.test(attribute) || /^on/i.test(attribute)) return;
    if (/^(href|src|action|formaction|srcdoc|style|xlink:href)$/i.test(attribute)) return;
    let copyFrom = null;
    const copy = /^\[([a-zA-Z][\w-]*)\]$/.exec(value);
    if (copy !== null) copyFrom = copy[1];
    else if (!/^(?:|true|false|-?\d+)$/.test(value)) return;
    dumangoEditElements(selector, "stay", element => {
        const newValue = copyFrom === null ? value : element.getAttribute(copyFrom);
        if (newValue !== null && element.getAttribute(attribute) !== newValue) element.setAttribute(attribute, newValue);
    });
}

//! remove-node-text.js aliases: rmnt.js deps: dumango-safe.fn
function removeNodeText(nodeName = "", pattern = "") {
    const safe = dumangoSafe();
    if (nodeName === "") return;
    // A name is matched whole, unless it is a regular expression.
    const nameIsRegex = /^\/.+\/[gimsu]*$/.test(nodeName);
    const namePattern = nameIsRegex ? safe.patternToRegex(nodeName, "i") : null;
    const wantedName = nodeName.toLowerCase();
    const textPattern = safe.initPattern(pattern, "s");
    const check = node => {
        const name = node.nodeName.toLowerCase();
        if (namePattern !== null ? !safe.Reflect_apply(safe.RegExp_test, namePattern, [name]) : name !== wantedName) return;
        const text = node.textContent;
        if (text === "" || !safe.testPattern(textPattern, text)) return;
        node.textContent = "";
    };
    const observer = new MutationObserver(records => {
        for (const record of records) {
            for (const node of record.addedNodes) check(node);
        }
    });
    const start = () => {
        observer.observe(document, { childList: true, subtree: true });
        const walker = document.createTreeWalker(document, NodeFilter.SHOW_ELEMENT | NodeFilter.SHOW_TEXT);
        for (let node = walker.nextNode(); node !== null; node = walker.nextNode()) check(node);
    };
    start();
    // The page's own nodes are parsed by the time it has loaded; later ones are not watched.
    safe.Reflect_apply(safe.addEventListener, globalThis, ["load", () => setTimeout(() => observer.disconnect(), 1000), { once: true }]);
}

//! window.open-defuser.js aliases: nowoif.js no-window-open-if.js prevent-window-open.js deps: dumango-safe.fn
function preventWindowOpen(pattern = "", delay = "", decoy = "") {
    const safe = dumangoSafe();
    const urlPattern = safe.initPattern(pattern);
    const decoyWindow = () => {
        const noop = function() {};
        return new safe.Proxy({ closed: false, opener: null, closeDelay: delay }, {
            get(target, property) {
                if (property in target) return target[property];
                if (property === "close") return () => { target.closed = true; };
                if (property === "document" || property === "location") return {};
                if (property === Symbol.toPrimitive || property === "toString") return () => "[object Window]";
                return noop;
            },
            set() { return true; },
        });
    };
    globalThis.open = new safe.Proxy(globalThis.open, {
        apply(target, thisArg, args) {
            const url = args.length > 0 && args[0] !== undefined ? safe.String(args[0]) : "";
            if (!safe.testPattern(urlPattern, url)) return safe.Reflect_apply(target, thisArg, args);
            return decoy === "" ? decoyWindow() : null;
        },
    });
}

//! href-sanitizer.js deps: dumango-attributes.fn
function hrefSanitizer(selector = "", source = "") {
    if (selector === "") return;
    const valid = text => {
        try {
            const url = new URL(text, document.baseURI);
            return url.protocol === "http:" || url.protocol === "https:" ? url.href : null;
        } catch {
            return null;
        }
    };
    dumangoEditElements(selector, "stay", element => {
        if (!(element instanceof HTMLAnchorElement)) return;
        let target = null;
        if (source === "" || source === "text") {
            target = valid(element.textContent.trim());
        } else if (source.startsWith("?")) {
            try {
                const value = new URL(element.href).searchParams.get(source.slice(1));
                if (value !== null) target = valid(value);
            } catch {}
        } else if (/^\[[\w-]+\]$/.test(source)) {
            const value = element.getAttribute(source.slice(1, -1));
            if (value !== null) target = valid(value);
        }
        if (target !== null && element.href !== target) element.setAttribute("href", target);
    });
}

//! nowebrtc.js deps: dumango-safe.fn
function noWebrtc() {
    const names = ["RTCPeerConnection", "webkitRTCPeerConnection", "mozRTCPeerConnection"];
    for (const name of names) {
        if (typeof globalThis[name] !== "function") continue;
        const Dummy = function() {};
        Dummy.prototype = {
            close() {},
            createDataChannel() {},
            createOffer() { return Promise.reject(new DOMException("", "NotAllowedError")); },
            setRemoteDescription() { return Promise.reject(new DOMException("", "NotAllowedError")); },
            toString() { return "[object RTCPeerConnection]"; },
        };
        globalThis[name] = Dummy;
    }
}

//! noeval.js deps: dumango-safe.fn
function noEval() {
    const safe = dumangoSafe();
    globalThis.eval = new safe.Proxy(globalThis.eval, {
        apply() { return undefined; },
    });
}

//! noeval-if.js aliases: prevent-eval-if.js deps: dumango-safe.fn
function noEvalIf(needle = "") {
    const safe = dumangoSafe();
    const pattern = safe.initPattern(needle, "s");
    globalThis.eval = new safe.Proxy(globalThis.eval, {
        apply(target, thisArg, args) {
            if (safe.testPattern(pattern, safe.String(args[0]))) return undefined;
            return safe.Reflect_apply(target, thisArg, args);
        },
    });
}

//! dumango-json.fn deps: dumango-safe.fn
// A function that removes `rawPrunePaths` from an object that has every one of `rawNeedlePaths`, or null where there is
// nothing to remove. In a path, `[]` and `*` stand for every key at that level. The function calls `removed`, if there is
// one, for each thing it removes.
function dumangoJsonPruner(rawPrunePaths, rawNeedlePaths) {
    const safe = dumangoSafe();
    if (rawPrunePaths === "") return null;
    const prunePaths = rawPrunePaths.split(/\s+/).filter(path => path !== "");
    const needlePaths = rawNeedlePaths.split(/\s+/).filter(path => path !== "");
    if (prunePaths.length === 0) return null;
    const visit = (root, path, callback) => {
        const parts = path.split(".");
        const step = (owner, index) => {
            if (owner === null || typeof owner !== "object") return;
            const part = parts[index];
            const last = index === parts.length - 1;
            const keys = part === "[]" || part === "*" ? safe.Object_keys(owner) : [part];
            for (const key of keys) {
                if (!(key in owner)) continue;
                if (last) callback(owner, key);
                else step(owner[key], index + 1);
            }
        };
        step(root, 0);
    };
    const has = (root, path) => {
        let found = false;
        visit(root, path, () => { found = true; });
        return found;
    };
    return (value, removed) => {
        if (value === null || typeof value !== "object") return value;
        if (needlePaths.length !== 0 && !needlePaths.every(path => has(value, path))) return value;
        for (const path of prunePaths) {
            visit(value, path, (owner, key) => {
                try {
                    delete owner[key];
                } catch {}
                if (removed !== undefined) removed();
            });
        }
        return value;
    };
}

// The text of a JSON document, pruned; the text as it was where it is not JSON or holds nothing to remove.
function dumangoPruneJsonText(prune, text) {
    const safe = dumangoSafe();
    let value;
    try {
        value = safe.JSON_parse(text);
    } catch {
        return text;
    }
    try {
        let changed = false;
        prune(value, () => { changed = true; });
        return changed ? safe.JSON_stringify(value) : text;
    } catch {
        return text;
    }
}

//! json-prune.js deps: dumango-json.fn
function jsonPrune(rawPrunePaths = "", rawNeedlePaths = "") {
    const safe = dumangoSafe();
    const prune = dumangoJsonPruner(rawPrunePaths, rawNeedlePaths);
    if (prune === null) return;
    JSON.parse = new safe.Proxy(JSON.parse, {
        apply(target, thisArg, args) {
            return prune(safe.Reflect_apply(target, thisArg, args));
        },
    });
    if (typeof Response === "function") {
        Response.prototype.json = new safe.Proxy(Response.prototype.json, {
            apply(target, thisArg, args) {
                return safe.Reflect_apply(target, thisArg, args).then(value => prune(value));
            },
        });
    }
}

//! dumango-edit-fetch.fn deps: dumango-fetch.fn
// Passes the text of the responses to matching calls to `fetch` through `edit`.
function dumangoEditFetchResponse(propsToMatch, edit) {
    const safe = dumangoSafe();
    const matches = propsToMatch === "" ? () => true : dumangoRequestMatcher(propsToMatch);
    if (matches === null) return;
    globalThis.fetch = new safe.Proxy(globalThis.fetch, {
        apply(target, thisArg, args) {
            const promise = safe.Reflect_apply(target, thisArg, args);
            const details = dumangoFetchDetails(args);
            if (details === null || !matches(details)) return promise;
            return promise.then(response => {
                // NB: An opaque response has no text to edit, and a failed read leaves the response as it was.
                if (response.type === "opaque" || response.body === null) return response;
                return response.clone().text().then(text => {
                    const edited = edit(text);
                    if (edited === text) return response;
                    const replacement = new Response(edited, { status: response.status, statusText: response.statusText, headers: response.headers });
                    try {
                        safe.Object_defineProperty(replacement, "url", { value: response.url });
                        safe.Object_defineProperty(replacement, "type", { value: response.type });
                        safe.Object_defineProperty(replacement, "redirected", { value: response.redirected });
                    } catch {}
                    return replacement;
                }, () => response);
            });
        },
    });
}

//! dumango-edit-xhr.fn deps: dumango-props.fn
// Passes the text of the responses to matching XMLHttpRequests through `edit`.
function dumangoEditXhrResponse(propsToMatch, edit) {
    const safe = dumangoSafe();
    const matches = propsToMatch === "" ? () => true : dumangoRequestMatcher(propsToMatch);
    if (matches === null) return;
    const prototype = XMLHttpRequest.prototype;
    const nativeOpen = prototype.open;
    const watched = new WeakMap();
    prototype.open = function(method, url, ...rest) {
        let details = null;
        try {
            details = { method: safe.String(method).toUpperCase(), url: new URL(safe.String(url), document.baseURI).href };
        } catch {}
        if (details !== null && matches(details)) watched.set(this, { edited: undefined });
        else watched.delete(this);
        return safe.Reflect_apply(nativeOpen, this, [method, url, ...rest]);
    };
    const responseText = safe.Object_getOwnPropertyDescriptor(prototype, "responseText");
    const response = safe.Object_getOwnPropertyDescriptor(prototype, "response");
    if (!responseText || !response || typeof responseText.get !== "function" || typeof response.get !== "function") return;
    const editedText = xhr => {
        const state = watched.get(xhr);
        const original = safe.Reflect_apply(responseText.get, xhr, []);
        if (state === undefined || xhr.readyState !== 4) return original;
        if (state.edited === undefined) state.edited = edit(original);
        return state.edited;
    };
    safe.Object_defineProperty(prototype, "responseText", {
        configurable: true,
        enumerable: true,
        get() { return editedText(this); },
    });
    safe.Object_defineProperty(prototype, "response", {
        configurable: true,
        enumerable: true,
        get() {
            const type = this.responseType;
            if (!watched.has(this) || (type !== "" && type !== "text" && type !== "json")) return safe.Reflect_apply(response.get, this, []);
            if (type !== "json") return editedText(this);
            const text = editedText(this);
            try {
                return safe.JSON_parse(text);
            } catch {
                return null;
            }
        },
    });
}

//! json-prune-fetch-response.js deps: dumango-options.fn dumango-json.fn dumango-edit-fetch.fn
function jsonPruneFetchResponse(rawPrunePaths = "", rawNeedlePaths = "", ...options) {
    const prune = dumangoJsonPruner(rawPrunePaths, rawNeedlePaths);
    if (prune === null) return;
    dumangoEditFetchResponse(dumangoOption(options, "propsToMatch"), text => dumangoPruneJsonText(prune, text));
}

//! json-prune-xhr-response.js deps: dumango-options.fn dumango-json.fn dumango-edit-xhr.fn
function jsonPruneXhrResponse(rawPrunePaths = "", rawNeedlePaths = "", ...options) {
    const prune = dumangoJsonPruner(rawPrunePaths, rawNeedlePaths);
    if (prune === null) return;
    dumangoEditXhrResponse(dumangoOption(options, "propsToMatch"), text => dumangoPruneJsonText(prune, text));
}

//! fuckadblock.js-3.2.0 aliases: nofab.js fuckadblock.js deps: dumango-safe.fn
function noFuckAdBlock() {
    const Stub = function() {};
    const methods = ["check", "clearEvent", "emitEvent", "setOption", "setOptions"];
    for (const method of methods) Stub.prototype[method] = function() { return this; };
    Stub.prototype.on = function(detected, callback) {
        if (!detected && typeof callback === "function") setTimeout(callback, 1);
        return this;
    };
    Stub.prototype.onDetected = function() { return this; };
    Stub.prototype.onNotDetected = function(callback) {
        if (typeof callback === "function") setTimeout(callback, 1);
        return this;
    };
    for (const name of ["FuckAdBlock", "BlockAdBlock", "SniffAdBlock"]) globalThis[name] = Stub;
    for (const name of ["fuckAdBlock", "blockAdBlock", "sniffAdBlock"]) globalThis[name] = new Stub();
}

//! no-requestAnimationFrame-if.js aliases: norafif.js prevent-requestAnimationFrame.js deps: dumango-safe.fn
function noRequestAnimationFrameIf(needle = "") {
    const safe = dumangoSafe();
    const pattern = safe.initPattern(needle, "s");
    if (pattern.matchAll) return;
    globalThis.requestAnimationFrame = new safe.Proxy(globalThis.requestAnimationFrame, {
        apply(target, thisArg, args) {
            if (safe.testPattern(pattern, safe.stringOf(args[0]))) args[0] = function() {};
            return safe.Reflect_apply(target, thisArg, args);
        },
    });
}

//! bab-defuser.js aliases: nobab.js deps: dumango-safe.fn
// Stops BlockAdBlock, which hides its check in code that it hands to `eval` or `setTimeout`.
function babDefuser() {
    const safe = dumangoSafe();
    const signatures = [
        ["blockadblock"],
        ["babasbm"],
        [/getItem\('babn'\)/],
        ["getElementById", "String.fromCharCode", "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789", "charAt",
            "DOMContentLoaded", "AdBlock", "addEventListener", "doScroll", "fromCharCode", "<<2|r>>4", "sessionStorage",
            "clientWidth", "localStorage", "Math", "random"],
    ];
    const isBab = code => {
        if (typeof code !== "string" || code.length < 10) return false;
        return signatures.some(signature => signature.every(part => (typeof part === "string" ? code.includes(part) : part.test(code))));
    };
    globalThis.eval = new safe.Proxy(globalThis.eval, {
        apply(target, thisArg, args) {
            if (isBab(args[0])) return undefined;
            return safe.Reflect_apply(target, thisArg, args);
        },
    });
    globalThis.setTimeout = new safe.Proxy(globalThis.setTimeout, {
        apply(target, thisArg, args) {
            if (isBab(safe.stringOf(args[0]))) args[0] = function() {};
            return safe.Reflect_apply(target, thisArg, args);
        },
    });
}

//! popads-dummy.js deps: dumango-safe.fn
function popadsDummy() {
    const safe = dumangoSafe();
    for (const name of ["PopAds", "popns"]) {
        try {
            delete globalThis[name];
            safe.Object_defineProperty(globalThis, name, { configurable: false, value: {} });
        } catch {}
    }
}

//! trusted-set-cookie.js trusted deps: dumango-safe.fn
function trustedSetCookie(name = "", value = "", offsetExpiresSec = "", path = "") {
    const safe = dumangoSafe();
    if (name === "" || /[;=\s]/.test(name)) return;
    let text = value;
    if (value === "$now$") text = safe.String(Date.now());
    else if (value === "$currentDate$") text = new Date().toUTCString();
    else if (value === "$currentISODate$") text = new Date().toISOString();
    if (/[;\r\n]/.test(text)) return;
    let cookie = `${name}=${encodeURIComponent(text)}`;
    let seconds = 0;
    if (offsetExpiresSec === "1day") seconds = 24 * 60 * 60;
    else if (offsetExpiresSec === "1year") seconds = 365 * 24 * 60 * 60;
    else if (/^\d+$/.test(offsetExpiresSec)) seconds = parseInt(offsetExpiresSec, 10);
    if (seconds > 0) cookie += `; expires=${new Date(Date.now() + seconds * 1000).toUTCString()}`;
    if (path === "" || path === "/") cookie += "; path=/";
    try {
        if (document.cookie.split(/\s*;\s*/).includes(`${name}=${encodeURIComponent(text)}`)) return;
        document.cookie = cookie;
    } catch {}
}

//! trusted-set-local-storage-item.js trusted deps: dumango-safe.fn
function trustedSetLocalStorageItem(key = "", value = "") {
    const safe = dumangoSafe();
    if (key === "") return;
    let text = value;
    if (value === "$now$") text = safe.String(Date.now());
    else if (value === "$currentDate$") text = new Date().toUTCString();
    else if (value === "$currentISODate$") text = new Date().toISOString();
    try {
        if (value === "$remove$") localStorage.removeItem(key);
        else localStorage.setItem(key, text);
    } catch {}
}

//! trusted-set-attr.js trusted deps: dumango-attributes.fn
function trustedSetAttr(selector = "", attribute = "", value = "") {
    // NB: Even a trusted list never gets to run code through an attribute.
    if (selector === "" || !/^[a-zA-Z][\w:-]*$/.test(attribute) || /^on/i.test(attribute) || /^srcdoc$/i.test(attribute)) return;
    if (/^\s*(?:javascript|vbscript|data):/i.test(value)) return;
    dumangoEditElements(selector, "stay", element => {
        if (element.getAttribute(attribute) !== value) element.setAttribute(attribute, value);
    });
}

//! dumango-replace.fn deps: dumango-safe.fn
// `pattern` as a regular expression that replaces every match, and the text to put in place of it.
function dumangoReplacement(pattern, replacement) {
    const safe = dumangoSafe();
    if (pattern === "") return null;
    const regex = safe.patternToRegex(pattern, "gms");
    const flags = regex.flags.includes("g") ? regex.flags : regex.flags + "g";
    return { regex: new safe.RegExp(regex.source, flags), replacement };
}

//! trusted-replace-node-text.js trusted aliases: trusted-rpnt.js replace-node-text.js rpnt.js deps: dumango-options.fn dumango-replace.fn
// Changes the text of nodes as they are added, before a script among them runs.
function trustedReplaceNodeText(nodeName = "", pattern = "", replacement = "", ...options) {
    const safe = dumangoSafe();
    const replace = dumangoReplacement(pattern, replacement);
    if (nodeName === "" || replace === null) return;
    const nameIsRegex = /^\/.+\/[gimsu]*$/.test(nodeName);
    const namePattern = nameIsRegex ? safe.patternToRegex(nodeName, "i") : null;
    const wantedName = nodeName.toLowerCase();
    const condition = safe.initPattern(dumangoOption(options, "condition"), "s");
    let remaining = parseInt(dumangoOption(options, "sedCount"), 10);
    if (!(remaining > 0)) remaining = Infinity;
    const check = node => {
        const name = node.nodeName.toLowerCase();
        if (namePattern !== null ? !safe.Reflect_apply(safe.RegExp_test, namePattern, [name]) : name !== wantedName) return;
        const text = node.textContent;
        if (text === "" || !safe.testPattern(condition, text)) return;
        replace.regex.lastIndex = 0;
        const edited = text.replace(replace.regex, replace.replacement);
        if (edited === text) return;
        node.textContent = edited;
        if (--remaining <= 0) observer.disconnect();
    };
    const observer = new MutationObserver(records => {
        for (const record of records) {
            for (const node of record.addedNodes) {
                check(node);
                if (node.nodeType === Node.TEXT_NODE && node.parentNode !== null) check(node.parentNode);
            }
        }
    });
    observer.observe(document, { childList: true, subtree: true });
    const walker = document.createTreeWalker(document, NodeFilter.SHOW_ELEMENT | NodeFilter.SHOW_TEXT);
    for (let node = walker.nextNode(); node !== null; node = walker.nextNode()) check(node);
    if (dumangoOption(options, "stay") !== "1")
        safe.Reflect_apply(safe.addEventListener, globalThis, ["load", () => setTimeout(() => observer.disconnect(), 1000), { once: true }]);
}

//! trusted-replace-fetch-response.js trusted aliases: trusted-rpfr.js deps: dumango-replace.fn dumango-edit-fetch.fn
function trustedReplaceFetchResponse(pattern = "", replacement = "", propsToMatch = "") {
    const replace = dumangoReplacement(pattern, replacement);
    if (replace === null) return;
    dumangoEditFetchResponse(propsToMatch, text => {
        replace.regex.lastIndex = 0;
        return text.replace(replace.regex, replace.replacement);
    });
}

//! trusted-replace-xhr-response.js trusted deps: dumango-replace.fn dumango-edit-xhr.fn
function trustedReplaceXhrResponse(pattern = "", replacement = "", propsToMatch = "") {
    const replace = dumangoReplacement(pattern, replacement);
    if (replace === null) return;
    dumangoEditXhrResponse(propsToMatch, text => {
        replace.regex.lastIndex = 0;
        return text.replace(replace.regex, replace.replacement);
    });
}

//! trusted-replace-argument.js trusted deps: dumango-options.fn dumango-chain.fn
// Calls the function at a chain of properties with one of its arguments replaced.
function trustedReplaceArgument(chain = "", rawPosition = "", rawValue = "", ...options) {
    const safe = dumangoSafe();
    if (chain === "" || rawPosition === "") return;
    const position = parseInt(rawPosition, 10);
    if (!Number.isInteger(position)) return;
    const value = safe.trustedValueFrom(rawValue);
    const condition = safe.initPattern(dumangoOption(options, "condition"), "s");
    dumangoChain(globalThis, chain, (owner, property) => {
        let original;
        try {
            original = owner[property];
        } catch {
            return;
        }
        if (typeof original !== "function") return;
        try {
            owner[property] = new safe.Proxy(original, {
                apply(target, thisArg, args) {
                    const index = position >= 0 ? position : args.length + position;
                    if (index >= 0 && index < args.length && safe.testPattern(condition, safe.stringOf(args[index]))) {
                        args = [...args];
                        args[index] = value.value;
                    }
                    return safe.Reflect_apply(target, thisArg, args);
                },
            });
        } catch {}
    });
}

//! trusted-prevent-dom-bypass.js trusted deps: dumango-chain.fn
// Keeps a page from getting fresh copies of what scriptlets changed, through the window of a frame it adds.
function trustedPreventDomBypass(methodPath = "", targetProperty = "") {
    const safe = dumangoSafe();
    if (methodPath === "") return;
    const fixFrame = frame => {
        if (!(frame instanceof HTMLIFrameElement)) return;
        let frameWindow;
        try {
            frameWindow = frame.contentWindow;
        } catch {
            return;
        }
        if (frameWindow === null) return;
        if (targetProperty === "") {
            try {
                safe.Object_defineProperty(frame, "contentWindow", { configurable: true, get() { return globalThis; } });
                safe.Object_defineProperty(frame, "contentDocument", { configurable: true, get() { return document; } });
            } catch {}
            return;
        }
        // Gives the frame's window this window's own version of the property.
        let source = globalThis;
        let target = frameWindow;
        const parts = targetProperty.split(".");
        try {
            for (const part of parts.slice(0, -1)) {
                source = source[part];
                target = target[part];
            }
            const last = parts[parts.length - 1];
            target[last] = source[last];
        } catch {}
    };
    const fixAll = (fixers, args) => {
        for (const argument of args) {
            // NB: A frame has a window only while it is in a document. Pages build large parts of themselves one element at
            //     a time before they insert them, so the steps in between must not search what is there already.
            if (!(argument instanceof Element) || !argument.isConnected) continue;
            const frames = argument.firstElementChild === null ? [] : argument.querySelectorAll("iframe");
            for (const fix of fixers) {
                fix(argument);
                for (const frame of frames) fix(frame);
            }
        }
    };
    // The lists name the same method once for each property. One replacement of the method takes care of all of them.
    const replaced = trustedPreventDomBypass.replaced ??= new WeakMap();
    dumangoChain(globalThis, methodPath, (owner, property) => {
        let original;
        try {
            original = owner[property];
        } catch {
            return;
        }
        if (typeof original !== "function") return;
        const known = replaced.get(original);
        if (known !== undefined) {
            known.push(fixFrame);
            return;
        }
        const fixers = [fixFrame];
        const replacement = new safe.Proxy(original, {
            apply(target, thisArg, args) {
                // A fragment is empty once its children are inserted.
                let inserted = args;
                if (args.some(argument => argument instanceof DocumentFragment))
                    inserted = args.flatMap(argument => argument instanceof DocumentFragment ? Array.from(argument.children) : [argument]);
                const result = safe.Reflect_apply(target, thisArg, args);
                fixAll(fixers, inserted);
                return result;
            },
        });
        try {
            owner[property] = replacement;
            replaced.set(replacement, fixers);
        } catch {}
    });
}
