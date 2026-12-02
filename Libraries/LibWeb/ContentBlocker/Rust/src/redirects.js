/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// What `$redirect` rules load in place of what they block, so that a page whose script waits for an ad or tracking
// script keeps working. The names and aliases follow those of uBlock Origin, which the lists are written for; the
// contents are written here from scratch and do nothing but stand in for the real thing.
//
// Each resource starts with a header line:  //! <name> [aliases: a b]
// The extension of the name gives its type. Leading comment lines of a resource are left out.

//! noop.js aliases: noopjs abp-resource:blank-js
(function() {})();

//! noop.txt aliases: nooptext

//! noop.html aliases: noopframe abp-resource:blank-html
<!DOCTYPE html><html><head><meta charset="utf-8"></head><body></body></html>

//! noop.css aliases: abp-resource:blank-css

//! noop.json aliases: noopjson
{}

//! noop-vmap1.xml aliases: noop-vmap1.0.xml noopvmap-1.0
<?xml version="1.0" encoding="UTF-8"?><vmap:VMAP xmlns:vmap="http://www.iab.net/videosuite/vmap" version="1.0"></vmap:VMAP>

//! noop-vast2.xml aliases: noopvast-2.0
<?xml version="1.0" encoding="UTF-8"?><VAST version="2.0"></VAST>

//! noop-vast3.xml aliases: noopvast-3.0
<?xml version="1.0" encoding="UTF-8"?><VAST version="3.0"></VAST>

//! noop-vast4.xml aliases: noopvast-4.0
<?xml version="1.0" encoding="UTF-8"?><VAST version="4.0"></VAST>

//! googlesyndication_adsbygoogle.js aliases: googlesyndication.com/adsbygoogle.js
(function() {
    const queue = window.adsbygoogle;
    const stub = { loaded: true, push() {} };
    try {
        Object.defineProperty(window, "adsbygoogle", { configurable: true, get() { return stub; }, set() {} });
    } catch {}
    if (Array.isArray(queue)) {
        for (const item of queue) {
            if (item && typeof item.onload === "function") setTimeout(item.onload, 1);
        }
    }
})();

//! googletagmanager_gtm.js aliases: googletagmanager.com/gtm.js
(function() {
    const runCallback = item => {
        if (item === null || typeof item !== "object") return;
        const callback = item.eventCallback;
        if (typeof callback === "function") setTimeout(callback, 1);
    };
    if (typeof window.ga !== "function") window.ga = function() {};
    const layer = window.dataLayer;
    if (Array.isArray(layer)) {
        const push = layer.push;
        layer.push = function(...items) {
            for (const item of items) runCallback(item);
            return push.apply(this, items);
        };
        for (const item of layer) runCallback(item);
    }
})();

//! google-analytics_analytics.js aliases: google-analytics.com/analytics.js googletagmanager_gtag.js google-analytics_ga.js
(function() {
    const noop = function() {};
    const tracker = { get() {}, set() {}, send() {} };
    const name = window.GoogleAnalyticsObject || "ga";
    const queue = window[name] && window[name].q;
    const ga = function(...args) {
        const last = args[args.length - 1];
        if (last !== null && typeof last === "object" && typeof last.hitCallback === "function") {
            try {
                last.hitCallback();
            } catch {}
        } else if (typeof last === "function") {
            try {
                last(tracker);
            } catch {}
        }
    };
    ga.create = () => tracker;
    ga.getByName = () => tracker;
    ga.getAll = () => [tracker];
    ga.remove = noop;
    ga.loaded = true;
    window[name] = ga;
    if (Array.isArray(queue)) {
        for (const args of queue) {
            try {
                ga(...args);
            } catch {}
        }
    }
    const layer = window.dataLayer;
    if (Array.isArray(layer)) {
        for (const item of layer) {
            if (item && typeof item.eventCallback === "function") setTimeout(item.eventCallback, 1);
        }
    }
    if (typeof window.gtag !== "function") window.gtag = noop;
})();

//! googletagservices_gpt.js aliases: googletagservices.com/gpt.js
(function() {
    const noop = function() {};
    const returnThis = function() { return this; };
    const returnNull = () => null;
    const returnEmpty = () => [];
    const slotPrototype = {
        addService: returnThis, clearCategoryExclusions: returnThis, clearTargeting: returnThis,
        defineSizeMapping: returnThis, get: returnNull, getAdUnitPath: () => "", getAttributeKeys: returnEmpty,
        getCategoryExclusions: returnEmpty, getDomId: () => "", getResponseInformation: returnNull,
        getSlotElementId: () => "", getSlotId: returnThis, getTargeting: returnEmpty, getTargetingKeys: returnEmpty,
        set: returnThis, setCategoryExclusion: returnThis, setClickUrl: returnThis, setCollapseEmptyDiv: returnThis,
        setConfig: returnThis, setTargeting: returnThis, updateTargetingFromMap: returnThis,
    };
    const makeSlot = (path, size, id) => {
        const slot = Object.create(slotPrototype);
        slot.getAdUnitPath = () => (typeof path === "string" ? path : "");
        slot.getSlotElementId = () => (typeof id === "string" ? id : "");
        slot.getDomId = slot.getSlotElementId;
        return slot;
    };
    const listeners = [];
    const service = {
        addEventListener(type, listener) {
            if (typeof listener === "function") listeners.push({ type, listener });
            return this;
        },
        removeEventListener: () => true,
        clear: () => true, clearCategoryExclusions: returnThis, clearTagForChildDirectedTreatment: returnThis,
        clearTargeting: returnThis, collapseEmptyDivs: returnThis, defineOutOfPagePassback: returnNull,
        definePassback: returnNull, disableInitialLoad: noop, display: noop, enableAsyncRendering: () => true,
        enableLazyLoad: noop, enableSingleRequest: () => true, enableSyncRendering: () => true, enableVideoAds: noop,
        get: returnNull, getAttributeKeys: returnEmpty, getTargeting: returnEmpty, getTargetingKeys: returnEmpty,
        getSlots: returnEmpty, getSlotIdMap: () => ({}), isInitialLoadDisabled: () => false, refresh: noop, set: returnThis,
        setCategoryExclusion: returnThis, setCentering: noop, setCookieOptions: returnThis, setForceSafeFrame: returnThis,
        setLocation: returnThis, setPrivacySettings: returnThis, setPublisherProvidedId: returnThis,
        setRequestNonPersonalizedAds: returnThis, setSafeFrameConfig: returnThis, setTagForChildDirectedTreatment: returnThis,
        setTargeting: returnThis, setVideoContent: returnThis, updateCorrelator: noop,
    };
    const companionAds = { addEventListener: returnThis, enableSyncLoading: noop, setRefreshUnfilledSlots: noop };
    const content = { addEventListener: returnThis, setContent: noop };
    const commandQueue = { push(...commands) { for (const command of commands) { try { command(); } catch {} } return 0; } };
    const existing = window.googletag && window.googletag.cmd;
    const googletag = {
        apiReady: true,
        pubadsReady: true,
        cmd: commandQueue,
        companionAds: () => companionAds,
        content: () => content,
        defineOutOfPageSlot: (path, id) => makeSlot(path, null, id),
        defineSlot: (path, size, id) => makeSlot(path, size, id),
        destroySlots: () => true,
        disablePublisherConsole: noop,
        display: noop,
        enableServices: noop,
        getVersion: () => "",
        openConsole: noop,
        pubads: () => service,
        setAdIframeTitle: noop,
        setConfig: noop,
        sizeMapping() {
            const builder = { addSize: () => builder, build: returnNull };
            return builder;
        },
    };
    window.googletag = googletag;
    if (Array.isArray(existing)) commandQueue.push(...existing);
})();

//! amazon_apstag.js aliases: amazon-adsystem.com/aax2/apstag.js
(function() {
    const noop = function() {};
    window.apstag = {
        _Q: [],
        fetchBids(config, callback) {
            if (typeof callback === "function") setTimeout(() => callback([]), 1);
        },
        init: noop,
        setDisplayBids: noop,
        targetingKeys: () => [],
    };
})();

//! scorecardresearch_beacon.js aliases: scorecardresearch.com/beacon.js
(function() {
    window.COMSCORE = { beacon() {}, purge() { window._comscore = []; } };
})();

//! outbrain-widget.js aliases: widgets.outbrain.com/outbrain.js
(function() {
    const noop = function() {};
    const methods = ["callClick", "callLoadMore", "callRecs", "callWhatIs", "callWidget", "debug", "getCountOfRecs",
        "getStat", "imageError", "manualVideoClicked", "onOdbReturn", "onVideoClick", "pageAnalyzerCallback", "renderSpaWidgets",
        "refreshSpaWidgets", "refreshWidget", "reloadWidget", "researchWidget", "returnedError", "returnedHtmlData",
        "returnedIrdData", "returnedJsonData", "scrollLoad", "showDescription", "testDataLoad", "videoLoaded", "videoPlay"];
    const external = {};
    for (const method of methods) external[method] = noop;
    window.OBR = window.OBR || {};
    window.OBR.extern = external;
})();

//! chartbeat.js aliases: static.chartbeat.com/chartbeat.js
(function() {
    const noop = function() {};
    window.pSUPERFLY = { activity: noop, virtualPage: noop };
})();

//! prebid-ads.js
(function() {
    window.canRunAds = true;
    window.isAdBlockActive = false;
})();

//! popads.net.js aliases: popads.net
(function() {
    const magic = String.fromCharCode(Date.now() % 26 + 97) + Math.floor(Math.random() * 982451653 + 982451653).toString(36);
    const abort = function() { throw new ReferenceError(magic); };
    for (const name of ["PopAds", "popns"]) {
        try {
            Object.defineProperty(window, name, { configurable: false, get: abort, set: abort });
        } catch {}
    }
    window.addEventListener("error", event => {
        if (typeof event.message === "string" && event.message.includes(magic)) event.preventDefault();
    }, true);
})();

//! fingerprint2.js
(function() {
    const hash = Math.floor(Math.random() * 0x100000000).toString(16).padStart(8, "0").repeat(4);
    const Fingerprint2 = function() {};
    Fingerprint2.get = function(options, callback) {
        if (typeof options === "function") callback = options;
        if (typeof callback === "function") setTimeout(() => callback([]), 1);
    };
    Fingerprint2.getPromise = () => Promise.resolve([]);
    Fingerprint2.getV18 = function(options, callback) {
        if (typeof options === "function") callback = options;
        if (typeof callback === "function") setTimeout(() => callback(hash, []), 1);
    };
    Fingerprint2.x64hash128 = () => hash;
    Fingerprint2.prototype = {
        get(callback) {
            if (typeof callback === "function") setTimeout(() => callback(hash, []), 1);
        },
    };
    window.Fingerprint2 = Fingerprint2;
})();

//! optimizely.js
(function() {
    const noop = function() {};
    window.optimizely = { data: {}, get: () => ({}), push: noop };
})();
