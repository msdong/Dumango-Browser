(context => {
    "use strict";
    const bridge = globalThis.__dumangoExtensionBridge;
    delete globalThis.__dumangoExtensionBridge;
    const id = context.id;
    const isPage = context.kind === "page";
    const manifest = context.manifest ?? {};
    const unsupported = name => () => Promise.reject(new Error(`${name} wird nicht unterstützt`));
    const report = error => {
        try {
            globalThis.reportError(error);
        } catch {
            console.error(error);
        }
    };

    const call = (method, argument) => bridge(method, JSON.stringify(argument ?? null)).then(text => (text ? JSON.parse(text) : undefined));
    const api = {};
    const withCallback = (promise, callback) => {
        if (typeof callback !== "function") return promise;
        promise.then(
            value => {
                try {
                    callback(value);
                } catch (error) {
                    report(error);
                }
            },
            error => {
                api.runtime.lastError = { message: String((error && error.message) || error) };
                try {
                    callback();
                } catch (callbackError) {
                    report(callbackError);
                } finally {
                    api.runtime.lastError = undefined;
                }
            }
        );
        return undefined;
    };
    const lastCallback = args => (typeof args[args.length - 1] === "function" ? args.pop() : undefined);

    const listenerLists = new Map();
    const event = name => {
        if (!listenerLists.has(name)) listenerLists.set(name, []);
        const list = listenerLists.get(name);
        return {
            addListener: listener => {
                if (typeof listener === "function" && !list.includes(listener)) list.push(listener);
            },
            removeListener: listener => {
                const index = list.indexOf(listener);
                if (index >= 0) list.splice(index, 1);
            },
            hasListener: listener => list.includes(listener),
            hasListeners: () => list.length > 0,
        };
    };
    const listeners = name => [...(listenerLists.get(name) ?? [])];
    const fire = (name, ...args) => {
        for (const listener of listeners(name)) {
            try {
                listener(...args);
            } catch (error) {
                report(error);
            }
        }
    };
    const inertEvent = () => ({ addListener() {}, removeListener() {}, hasListener: () => false, hasListeners: () => false });

    // Ports: https://developer.chrome.com/docs/extensions/reference/api/runtime#type-Port
    const ports = new Map();
    const makePort = (name, sender, side, portId) => {
        const state = { portId, side, queue: [], connected: true };
        const onMessage = `port:${Math.random()}:message`;
        const onDisconnect = `port:${Math.random()}:disconnect`;
        const port = {
            name: name ?? "",
            sender,
            onMessage: event(onMessage),
            onDisconnect: event(onDisconnect),
            postMessage: message => {
                if (!state.connected) throw new Error("Der Port ist getrennt");
                const data = JSON.parse(JSON.stringify(message ?? null));
                if (state.portId === undefined) state.queue.push(data);
                else call("port.post", { portId: state.portId, side: state.side, message: data }).catch(() => {});
            },
            disconnect: () => {
                if (!state.connected) return;
                state.connected = false;
                if (state.portId !== undefined) {
                    ports.delete(`${state.portId}:${state.side}`);
                    call("port.disconnect", { portId: state.portId, side: state.side }).catch(() => {});
                }
            },
        };
        state.port = port;
        state.onMessage = onMessage;
        state.onDisconnect = onDisconnect;
        state.attach = newPortId => {
            state.portId = newPortId;
            ports.set(`${newPortId}:${state.side}`, state);
            if (!state.connected) {
                ports.delete(`${newPortId}:${state.side}`);
                call("port.disconnect", { portId: newPortId, side: state.side }).catch(() => {});
                return;
            }
            for (const message of state.queue.splice(0)) call("port.post", { portId: newPortId, side: state.side, message }).catch(() => {});
        };
        state.closeFromOtherSide = error => {
            if (!state.connected) return;
            state.connected = false;
            ports.delete(`${state.portId}:${state.side}`);
            if (error) api.runtime.lastError = { message: error };
            try {
                fire(onDisconnect, port);
            } finally {
                api.runtime.lastError = undefined;
            }
        };
        if (portId !== undefined) state.attach(portId);
        return state;
    };
    const connect = (target, connectInfo) => {
        const state = makePort(connectInfo?.name, undefined, "opener");
        call("runtime.connect", { ...target, name: connectInfo?.name ?? "" }).then(
            result => state.attach(result.portId),
            error => queueMicrotask(() => state.closeFromOtherSide(String((error && error.message) || error)))
        );
        return state.port;
    };

    const getMessage = (name, substitutions) => {
        const messages = context.messages ?? {};
        const key = Object.keys(messages).find(key => key.toLowerCase() === String(name).toLowerCase());
        if (key === undefined) {
            if (String(name) === "@@extension_id") return id;
            if (String(name) === "@@ui_locale") return "de";
            if (String(name) === "@@bidi_dir") return "ltr";
            return "";
        }
        const entry = messages[key];
        let message = entry.message ?? "";
        const values = Array.isArray(substitutions) ? substitutions : substitutions === undefined ? [] : [substitutions];
        message = message.replace(/\$([a-z0-9_@]+)\$/gi, (whole, placeholder) => {
            const placeholders = entry.placeholders ?? {};
            const found = Object.keys(placeholders).find(key => key.toLowerCase() === placeholder.toLowerCase());
            return found !== undefined ? (placeholders[found].content ?? "") : whole;
        });
        return message.replace(/\$(\d)/g, (whole, digit) => String(values[Number(digit) - 1] ?? ""));
    };

    const storageArea = area => ({
        get: (keys, callback) => withCallback(call("storage.get", { area, keys: typeof keys === "function" ? null : (keys ?? null) }), typeof keys === "function" ? keys : callback),
        set: (items, callback) => withCallback(call("storage.set", { area, items: JSON.parse(JSON.stringify(items ?? {})) }), callback),
        remove: (keys, callback) => withCallback(call("storage.remove", { area, keys }), callback),
        clear: callback => withCallback(call("storage.clear", { area }), callback),
        getBytesInUse: (keys, callback) => withCallback(Promise.resolve(0), typeof keys === "function" ? keys : callback),
        setAccessLevel: (options, callback) => withCallback(Promise.resolve(), callback),
        onChanged: event(`storage.${area}.changed`),
        QUOTA_BYTES: 10485760,
    });

    const getURL = path => `dumango-extension://${id}/${String(path ?? "").replace(/^\/+/, "")}`;
    api.runtime = {
        id,
        lastError: undefined,
        getURL,
        getManifest: () => JSON.parse(JSON.stringify(manifest)),
        sendMessage: (...args) => {
            const callback = lastCallback(args);
            // NB: An extension id comes first when there are two or more arguments and the first is a string or null.
            if (args.length >= 2 && (typeof args[0] === "string" || args[0] === null || args[0] === undefined) && !(args.length === 2 && typeof args[1] === "object" && args[1] !== null && "includeTlsChannelId" in args[1])) args.shift();
            const message = JSON.parse(JSON.stringify(args[0] ?? null));
            return withCallback(call("runtime.sendMessage", { message }), callback);
        },
        onMessage: event("runtime.message"),
        onMessageExternal: inertEvent(),
        connect: (...args) => {
            const connectInfo = typeof args[args.length - 1] === "object" && args[args.length - 1] !== null ? args[args.length - 1] : undefined;
            return connect({}, connectInfo);
        },
        onConnect: event("runtime.connect"),
        onConnectExternal: inertEvent(),
        onInstalled: event("runtime.installed"),
        onStartup: event("runtime.startup"),
        onSuspend: inertEvent(),
        onSuspendCanceled: inertEvent(),
        onUpdateAvailable: inertEvent(),
        onRestartRequired: inertEvent(),
        getPlatformInfo: callback => withCallback(Promise.resolve({ os: context.os ?? "linux", arch: "x86-64", nacl_arch: "x86-64" }), callback),
        getBrowserInfo: callback => withCallback(Promise.resolve({ name: "Dumango", vendor: "Dumango", version: context.browserVersion ?? "", buildID: "" }), callback),
        setUninstallURL: (url, callback) => withCallback(Promise.resolve(), callback),
        requestUpdateCheck: callback => withCallback(Promise.resolve({ status: "no_update" }), callback),
        PlatformOs: { LINUX: "linux", WIN: "win", MAC: "mac", ANDROID: "android", CROS: "cros", OPENBSD: "openbsd" },
    };
    api.storage = {
        local: storageArea("local"),
        sync: storageArea("sync"),
        session: storageArea("session"),
        managed: {
            get: (keys, callback) => withCallback(Promise.resolve({}), typeof keys === "function" ? keys : callback),
            onChanged: inertEvent(),
        },
        onChanged: event("storage.changed"),
    };
    api.i18n = {
        getMessage,
        getUILanguage: () => "de",
        getAcceptLanguages: callback => withCallback(Promise.resolve(["de", "en"]), callback),
        detectLanguage: (text, callback) => withCallback(Promise.resolve({ isReliable: false, languages: [] }), callback),
    };
    api.extension = { getURL, inIncognitoContext: false, lastError: undefined };

    if (isPage) {
        const hostPermissions = context.hostPermissions ?? [];
        const permissions = context.permissions ?? [];
        Object.assign(api.runtime, {
            openOptionsPage: callback => withCallback(call("runtime.openOptionsPage"), callback),
            reload: () => {
                call("runtime.reload").catch(() => {});
            },
            getBackgroundPage: callback => withCallback(Promise.resolve(null), callback),
            getContexts: (filter, callback) => withCallback(Promise.resolve([]), callback),
        });
        Object.assign(api.extension, {
            getBackgroundPage: () => null,
            getViews: () => [],
            isAllowedIncognitoAccess: callback => withCallback(Promise.resolve(false), callback),
            isAllowedFileSchemeAccess: callback => withCallback(Promise.resolve(false), callback),
            setUpdateUrlData: () => {},
        });

        const tabArgument = (args, fallback) => (typeof args[0] === "number" ? args.shift() : fallback);
        api.tabs = {
            TAB_ID_NONE: -1,
            query: (queryInfo, callback) => withCallback(call("tabs.query", queryInfo ?? {}), callback),
            get: (tabId, callback) => withCallback(call("tabs.get", { tabId }), callback),
            getCurrent: callback => withCallback(call("tabs.getCurrent"), callback),
            create: (properties, callback) => withCallback(call("tabs.create", properties ?? {}), callback),
            update: (...args) => {
                const callback = lastCallback(args);
                const tabId = tabArgument(args, undefined);
                return withCallback(call("tabs.update", { tabId, properties: args[0] ?? {} }), callback);
            },
            remove: (tabIds, callback) => withCallback(call("tabs.remove", { tabIds: Array.isArray(tabIds) ? tabIds : [tabIds] }), callback),
            reload: (...args) => {
                const callback = lastCallback(args);
                const tabId = tabArgument(args, undefined);
                return withCallback(call("tabs.reload", { tabId, bypassCache: !!args[0]?.bypassCache }), callback);
            },
            duplicate: (tabId, callback) => withCallback(call("tabs.duplicate", { tabId }), callback),
            highlight: (info, callback) => withCallback(Promise.resolve(), callback),
            move: (tabIds, properties, callback) => withCallback(Promise.resolve([]), callback),
            discard: (tabId, callback) => withCallback(Promise.resolve(), callback),
            sendMessage: (tabId, message, ...rest) => {
                const callback = lastCallback(rest);
                const options = rest[0] ?? {};
                return withCallback(call("tabs.sendMessage", { tabId, frameId: options.frameId, message: JSON.parse(JSON.stringify(message ?? null)) }), callback);
            },
            connect: (tabId, connectInfo) => connect({ tabId, frameId: connectInfo?.frameId }, connectInfo),
            executeScript: (...args) => {
                const callback = lastCallback(args);
                const tabId = tabArgument(args, undefined);
                const details = args[0] ?? {};
                return withCallback(call("tabs.executeScript", { tabId, code: details.code, files: details.file ? [details.file] : [], allFrames: !!details.allFrames, frameId: details.frameId }), callback);
            },
            insertCSS: (...args) => {
                const callback = lastCallback(args);
                const tabId = tabArgument(args, undefined);
                const details = args[0] ?? {};
                return withCallback(call("tabs.insertCSS", { tabId, css: details.code, files: details.file ? [details.file] : [], allFrames: !!details.allFrames, frameId: details.frameId }), callback);
            },
            removeCSS: (...args) => withCallback(Promise.resolve(), lastCallback(args)),
            getZoom: (...args) => withCallback(Promise.resolve(1), lastCallback(args)),
            setZoom: (...args) => withCallback(Promise.resolve(), lastCallback(args)),
            getZoomSettings: (...args) => withCallback(Promise.resolve({ mode: "automatic", scope: "per-origin", defaultZoomFactor: 1 }), lastCallback(args)),
            setZoomSettings: (...args) => withCallback(Promise.resolve(), lastCallback(args)),
            detectLanguage: (...args) => withCallback(Promise.resolve("und"), lastCallback(args)),
            captureVisibleTab: unsupported("tabs.captureVisibleTab"),
            onCreated: event("tabs.created"),
            onUpdated: event("tabs.updated"),
            onRemoved: event("tabs.removed"),
            onActivated: event("tabs.activated"),
            onHighlighted: inertEvent(),
            onReplaced: inertEvent(),
            onAttached: inertEvent(),
            onDetached: inertEvent(),
            onMoved: inertEvent(),
            onZoomChange: inertEvent(),
        };
        api.windows = {
            WINDOW_ID_NONE: -1,
            WINDOW_ID_CURRENT: -2,
            get: (windowId, ...args) => withCallback(call("windows.get", { windowId, populate: !!args[0]?.populate }), lastCallback(args)),
            getCurrent: (...args) => withCallback(call("windows.getCurrent", { populate: !!args[0]?.populate }), lastCallback(args)),
            getLastFocused: (...args) => withCallback(call("windows.getCurrent", { populate: !!args[0]?.populate }), lastCallback(args)),
            getAll: (...args) => withCallback(call("windows.getAll", { populate: !!args[0]?.populate }), lastCallback(args)),
            create: (data, callback) => withCallback(call("windows.create", data ?? {}), callback),
            update: (windowId, info, callback) => withCallback(call("windows.get", { windowId }), callback),
            remove: (windowId, callback) => withCallback(call("windows.remove", { windowId }), callback),
            onCreated: inertEvent(),
            onRemoved: inertEvent(),
            onFocusChanged: event("windows.focusChanged"),
            onBoundsChanged: inertEvent(),
        };

        const executeInTab = (injection, code) =>
            call("tabs.executeScript", {
                tabId: injection.target?.tabId,
                frameIds: injection.target?.frameIds,
                allFrames: !!injection.target?.allFrames,
                files: injection.files ?? [],
                code,
                world: injection.world === "MAIN" ? "MAIN" : "ISOLATED",
                withFrames: true,
            });
        api.scripting = {
            executeScript: (injection, callback) => {
                let code;
                if (typeof injection.func === "function") code = `(${injection.func.toString()})(...${JSON.stringify(injection.args ?? [])})`;
                return withCallback(executeInTab(injection, code), callback);
            },
            insertCSS: (injection, callback) => withCallback(call("tabs.insertCSS", { tabId: injection.target?.tabId, allFrames: !!injection.target?.allFrames, css: injection.css, files: injection.files ?? [] }), callback),
            removeCSS: (injection, callback) => withCallback(Promise.resolve(), callback),
            registerContentScripts: (scripts, callback) => withCallback(Promise.resolve(), callback),
            unregisterContentScripts: (filter, callback) => withCallback(Promise.resolve(), callback),
            getRegisteredContentScripts: (filter, callback) => withCallback(Promise.resolve([]), typeof filter === "function" ? filter : callback),
            updateContentScripts: (scripts, callback) => withCallback(Promise.resolve(), callback),
            ExecutionWorld: { ISOLATED: "ISOLATED", MAIN: "MAIN" },
        };

        const actionCall = (method, details, callback) => withCallback(call("action.set", { method, details: JSON.parse(JSON.stringify(details ?? {})) }), callback);
        const actionGet = (method, details, callback) => withCallback(call("action.get", { method, details: details ?? {} }), callback);
        api.action = {
            setBadgeText: (details, callback) => actionCall("badgeText", details, callback),
            getBadgeText: (details, callback) => actionGet("badgeText", details, callback),
            setBadgeBackgroundColor: (details, callback) => actionCall("badgeBackgroundColor", details, callback),
            getBadgeBackgroundColor: (details, callback) => actionGet("badgeBackgroundColor", details, callback),
            setBadgeTextColor: (details, callback) => actionCall("badgeTextColor", details, callback),
            getBadgeTextColor: (details, callback) => actionGet("badgeTextColor", details, callback),
            setTitle: (details, callback) => actionCall("title", details, callback),
            getTitle: (details, callback) => actionGet("title", details, callback),
            setPopup: (details, callback) => actionCall("popup", details, callback),
            getPopup: (details, callback) => actionGet("popup", details, callback),
            setIcon: (details, callback) => {
                // NB: Image data is drawn by the extension; the browser takes it as a list of its pixels.
                const imageData = details?.imageData;
                let image;
                if (imageData) {
                    const data = imageData.width !== undefined ? imageData : imageData[Object.keys(imageData).sort((a, b) => b - a)[0]];
                    if (data) image = { width: data.width, height: data.height, data: Array.from(data.data) };
                }
                let path = details?.path;
                if (path && typeof path === "object") path = path[Object.keys(path).sort((a, b) => b - a)[0]];
                return actionCall("icon", { tabId: details?.tabId, path, image }, callback);
            },
            enable: (tabId, callback) => actionCall("enabled", { tabId: typeof tabId === "number" ? tabId : undefined, enabled: true }, typeof tabId === "function" ? tabId : callback),
            disable: (tabId, callback) => actionCall("enabled", { tabId: typeof tabId === "number" ? tabId : undefined, enabled: false }, typeof tabId === "function" ? tabId : callback),
            isEnabled: (tabId, callback) => withCallback(Promise.resolve(true), typeof tabId === "function" ? tabId : callback),
            openPopup: (options, callback) => withCallback(call("action.openPopup"), typeof options === "function" ? options : callback),
            getUserSettings: callback => withCallback(Promise.resolve({ isOnToolbar: true }), callback),
            onClicked: event("action.clicked"),
        };
        api.browserAction = api.action;
        api.pageAction = { ...api.action, show: (tabId, callback) => withCallback(Promise.resolve(), callback), hide: (tabId, callback) => withCallback(Promise.resolve(), callback) };

        // https://developer.chrome.com/docs/extensions/reference/api/alarms, kept while the background page runs.
        const alarms = new Map();
        const clearAlarm = name => {
            const alarm = alarms.get(name);
            if (!alarm) return false;
            clearTimeout(alarm.timer);
            alarms.delete(name);
            return true;
        };
        const scheduleAlarm = (name, when, periodInMinutes) => {
            const delay = Math.max(0, when - Date.now());
            const alarm = { name, scheduledTime: when, periodInMinutes };
            alarm.timer = setTimeout(() => {
                const info = { name, scheduledTime: alarm.scheduledTime, ...(periodInMinutes ? { periodInMinutes } : {}) };
                if (periodInMinutes) scheduleAlarm(name, Date.now() + periodInMinutes * 60000, periodInMinutes);
                else alarms.delete(name);
                fire("alarms.alarm", info);
            }, Math.min(delay, 2147483647));
            alarms.set(name, alarm);
        };
        const alarmInfo = alarm => ({ name: alarm.name, scheduledTime: alarm.scheduledTime, ...(alarm.periodInMinutes ? { periodInMinutes: alarm.periodInMinutes } : {}) });
        api.alarms = {
            create: (...args) => {
                const callback = lastCallback(args);
                const name = typeof args[0] === "string" ? args.shift() : "";
                const info = args[0] ?? {};
                clearAlarm(name);
                const when = info.when ?? Date.now() + (info.delayInMinutes ?? info.periodInMinutes ?? 0) * 60000;
                scheduleAlarm(name, when, info.periodInMinutes);
                return withCallback(Promise.resolve(), callback);
            },
            get: (...args) => {
                const callback = lastCallback(args);
                const alarm = alarms.get(typeof args[0] === "string" ? args[0] : "");
                return withCallback(Promise.resolve(alarm ? alarmInfo(alarm) : undefined), callback);
            },
            getAll: callback => withCallback(Promise.resolve([...alarms.values()].map(alarmInfo)), callback),
            clear: (...args) => {
                const callback = lastCallback(args);
                return withCallback(Promise.resolve(clearAlarm(typeof args[0] === "string" ? args[0] : "")), callback);
            },
            clearAll: callback => {
                const any = alarms.size > 0;
                for (const name of [...alarms.keys()]) clearAlarm(name);
                return withCallback(Promise.resolve(any), callback);
            },
            onAlarm: event("alarms.alarm"),
        };

        // NB: The browser shows no menus of extensions yet; the calls succeed so that extensions run on.
        let nextMenuId = 1;
        api.contextMenus = {
            create: (properties, callback) => {
                if (typeof callback === "function") queueMicrotask(callback);
                return properties?.id ?? nextMenuId++;
            },
            update: (menuId, properties, callback) => withCallback(Promise.resolve(), callback),
            remove: (menuId, callback) => withCallback(Promise.resolve(), callback),
            removeAll: callback => withCallback(Promise.resolve(), callback),
            refresh: callback => withCallback(Promise.resolve(), callback),
            onClicked: event("menus.clicked"),
            onShown: inertEvent(),
            onHidden: inertEvent(),
            ContextType: { ALL: "all", PAGE: "page", FRAME: "frame", SELECTION: "selection", LINK: "link", EDITABLE: "editable", IMAGE: "image", VIDEO: "video", AUDIO: "audio", BROWSER_ACTION: "browser_action", PAGE_ACTION: "page_action", ACTION: "action" },
        };
        api.menus = api.contextMenus;

        api.commands = {
            getAll: callback =>
                withCallback(
                    Promise.resolve(Object.entries(manifest.commands ?? {}).map(([name, command]) => ({ name, description: command.description ?? "", shortcut: "" }))),
                    callback
                ),
            onCommand: event("commands.command"),
        };

        const hasPermission = permission => permissions.includes(permission);
        const originGranted = origin => hostPermissions.includes("<all_urls>") || hostPermissions.includes(origin) || hostPermissions.some(pattern => pattern === "*://*/*" && /^(https?|wss?):/.test(origin));
        const contains = request => (request?.permissions ?? []).every(hasPermission) && (request?.origins ?? []).every(originGranted);
        api.permissions = {
            contains: (request, callback) => withCallback(Promise.resolve(contains(request)), callback),
            request: (request, callback) => withCallback(
                contains(request) ? Promise.resolve(true) : call("permissions.request", { permissions: [...(request?.permissions ?? [])], origins: [...(request?.origins ?? [])] }).then(result => result === true),
                callback),
            remove: (request, callback) => withCallback(call("permissions.remove", { permissions: [...(request?.permissions ?? [])], origins: [...(request?.origins ?? [])] }).then(result => result === true), callback),
            getAll: callback => withCallback(Promise.resolve({ permissions: [...permissions], origins: [...hostPermissions] }), callback),
            onAdded: event("permissions.added"),
            onRemoved: event("permissions.removed"),
        };
        // NB: The browser tells every page of the extension what the user granted or took back, so contains() knows.
        const updateGranted = (details, add) => {
            const apply = (list, items) => {
                for (const item of items ?? []) {
                    const index = list.indexOf(item);
                    if (add && index < 0) list.push(item);
                    if (!add && index >= 0) list.splice(index, 1);
                }
            };
            apply(permissions, details?.permissions);
            apply(hostPermissions, details?.origins);
        };
        api.permissions.onAdded.addListener(details => updateGranted(details, true));
        api.permissions.onRemoved.addListener(details => updateGranted(details, false));

        // NB: Buttons and images are not shown; the platform shows the title and the message, under the extension's name.
        let nextNotificationId = 1;
        api.notifications = {
            create: (...args) => {
                const callback = lastCallback(args);
                const givenId = typeof args[0] === "string" ? args.shift() : "";
                const notificationId = givenId !== "" ? givenId : `${Date.now()}-${nextNotificationId++}`;
                const options = args[0] ?? {};
                const details = { id: notificationId, title: String(options.title ?? ""), message: String(options.message ?? ""), requireInteraction: !!options.requireInteraction };
                return withCallback(call("notifications.create", details).then(() => notificationId), callback);
            },
            update: (notificationId, options, callback) => withCallback(
                call("notifications.getAll", {}).then(live => {
                    if (!live?.[notificationId]) return false;
                    return call("notifications.create", { id: notificationId, title: String(options?.title ?? ""), message: String(options?.message ?? ""), requireInteraction: !!options?.requireInteraction }).then(() => true);
                }), callback),
            clear: (notificationId, callback) => withCallback(call("notifications.clear", { id: String(notificationId) }).then(result => result === true), callback),
            getAll: callback => withCallback(call("notifications.getAll", {}).then(result => result ?? {}), callback),
            getPermissionLevel: callback => withCallback(Promise.resolve("granted"), callback),
            onClicked: event("notifications.clicked"),
            onClosed: event("notifications.closed"),
            onButtonClicked: inertEvent(),
            onShown: inertEvent(),
        };

        api.idle = {
            queryState: (interval, callback) => withCallback(Promise.resolve("active"), callback),
            setDetectionInterval: () => {},
            getAutoLockDelay: callback => withCallback(Promise.resolve(0), callback),
            onStateChanged: inertEvent(),
        };

        const webRequestEvent = inertEvent;
        api.webRequest = {
            onBeforeRequest: webRequestEvent(),
            onBeforeSendHeaders: webRequestEvent(),
            onSendHeaders: webRequestEvent(),
            onHeadersReceived: webRequestEvent(),
            onAuthRequired: webRequestEvent(),
            onResponseStarted: webRequestEvent(),
            onBeforeRedirect: webRequestEvent(),
            onCompleted: webRequestEvent(),
            onErrorOccurred: webRequestEvent(),
            handlerBehaviorChanged: callback => withCallback(Promise.resolve(), callback),
            MAX_HANDLER_BEHAVIOR_CHANGED_CALLS_PER_10_MINUTES: 20,
        };

        api.webNavigation = {
            getFrame: (details, callback) => withCallback(call("webNavigation.getFrame", details ?? {}), callback),
            getAllFrames: (details, callback) => withCallback(call("webNavigation.getAllFrames", details ?? {}), callback),
            onBeforeNavigate: event("webNavigation.beforeNavigate"),
            onCommitted: event("webNavigation.committed"),
            onDOMContentLoaded: event("webNavigation.domContentLoaded"),
            onCompleted: event("webNavigation.completed"),
            onErrorOccurred: inertEvent(),
            onCreatedNavigationTarget: inertEvent(),
            onReferenceFragmentUpdated: inertEvent(),
            onTabReplaced: inertEvent(),
            onHistoryStateUpdated: inertEvent(),
        };

        const setting = value => ({
            get: (details, callback) => withCallback(Promise.resolve({ value, levelOfControl: "controllable_by_this_extension" }), callback),
            set: (details, callback) => withCallback(Promise.resolve(), callback),
            clear: (details, callback) => withCallback(Promise.resolve(), callback),
            onChange: inertEvent(),
        });
        api.privacy = {
            services: {
                passwordSavingEnabled: setting(true),
                autofillEnabled: setting(true),
                autofillAddressEnabled: setting(true),
                autofillCreditCardEnabled: setting(true),
            },
            network: { networkPredictionEnabled: setting(false), webRTCIPHandlingPolicy: setting("default") },
            websites: { thirdPartyCookiesAllowed: setting(false), hyperlinkAuditingEnabled: setting(false), referrersEnabled: setting(true) },
        };

        const self = () => ({
            id,
            name: manifest.name ?? "",
            shortName: manifest.short_name ?? manifest.name ?? "",
            description: manifest.description ?? "",
            version: manifest.version ?? "",
            enabled: true,
            installType: "normal",
            type: "extension",
            mayDisable: true,
            permissions: [...permissions],
            hostPermissions: [...hostPermissions],
        });
        api.management = {
            getSelf: callback => withCallback(Promise.resolve(self()), callback),
            getAll: callback => withCallback(Promise.resolve([self()]), callback),
            onEnabled: inertEvent(),
            onDisabled: inertEvent(),
            onInstalled: inertEvent(),
            onUninstalled: inertEvent(),
        };
        api.theme = { getCurrent: (...args) => withCallback(Promise.resolve({}), lastCallback(args)), onUpdated: inertEvent() };
        api.offscreen = { createDocument: unsupported("offscreen.createDocument"), closeDocument: unsupported("offscreen.closeDocument"), hasDocument: () => Promise.resolve(false), Reason: {} };
        api.sidePanel = { setOptions: () => Promise.resolve(), setPanelBehavior: () => Promise.resolve(), open: unsupported("sidePanel.open") };
        api.sidebarAction = { open: unsupported("sidebarAction.open"), close: () => Promise.resolve(), toggle: unsupported("sidebarAction.toggle"), isOpen: () => Promise.resolve(false), setPanel: () => Promise.resolve() };
        api.downloads = {
            download: (options, callback) => withCallback(call("downloads.download", { url: options?.url, filename: options?.filename, saveAs: !!options?.saveAs }), callback),
            onChanged: inertEvent(),
        };
        api.dns = undefined;
        api.proxy = { settings: setting({ mode: "system" }), onRequest: inertEvent(), onError: inertEvent() };
        api.browsingData = { remove: () => Promise.resolve(), removeCache: () => Promise.resolve() };
        api.cookies = { get: () => Promise.resolve(null), getAll: () => Promise.resolve([]), set: unsupported("cookies.set"), remove: () => Promise.resolve(null), onChanged: inertEvent() };
        api.history = { search: () => Promise.resolve([]), onVisited: inertEvent() };
        api.topSites = { get: callback => withCallback(Promise.resolve([]), callback) };
        // https://developer.chrome.com/docs/extensions/reference/api/declarativeNetRequest
        const netRequest = method => (...args) => {
            const callback = lastCallback(args);
            const argument = typeof args[0] === "function" ? null : (args[0] ?? null);
            return withCallback(call(`declarativeNetRequest.${method}`, argument === null ? null : JSON.parse(JSON.stringify(argument))), callback);
        };
        const names = list => Object.fromEntries(list.map(name => [name.toUpperCase(), name]));
        api.declarativeNetRequest = {
            MAX_NUMBER_OF_DYNAMIC_RULES: 30000,
            MAX_NUMBER_OF_UNSAFE_DYNAMIC_RULES: 5000,
            MAX_NUMBER_OF_DYNAMIC_AND_SESSION_RULES: 30000,
            MAX_NUMBER_OF_SESSION_RULES: 5000,
            MAX_NUMBER_OF_UNSAFE_SESSION_RULES: 5000,
            MAX_NUMBER_OF_REGEX_RULES: 1000,
            MAX_NUMBER_OF_STATIC_RULESETS: 100,
            MAX_NUMBER_OF_ENABLED_STATIC_RULESETS: 50,
            MAX_NUMBER_OF_DISABLED_STATIC_RULES: 5000,
            GUARANTEED_MINIMUM_STATIC_RULES: 30000,
            GETMATCHEDRULES_QUOTA_INTERVAL: 10,
            MAX_GETMATCHEDRULES_CALLS_PER_INTERVAL: 20,
            DYNAMIC_RULESET_ID: "_dynamic",
            SESSION_RULESET_ID: "_session",
            ResourceType: names(["main_frame", "sub_frame", "stylesheet", "script", "image", "font", "object", "xmlhttprequest", "ping", "csp_report", "media", "websocket", "webtransport", "webbundle", "other"]),
            RequestMethod: names(["connect", "delete", "get", "head", "options", "patch", "post", "put", "other"]),
            RuleActionType: names(["block", "redirect", "allow", "upgradeScheme", "modifyHeaders", "allowAllRequests"]),
            DomainType: { FIRST_PARTY: "firstParty", THIRD_PARTY: "thirdParty" },
            HeaderOperation: names(["append", "set", "remove"]),
            UnsupportedRegexReason: { SYNTAX_ERROR: "syntaxError", MEMORY_LIMIT_EXCEEDED: "memoryLimitExceeded" },
            RuleConditionKeys: ["urlFilter", "regexFilter", "isUrlFilterCaseSensitive", "initiatorDomains", "excludedInitiatorDomains", "requestDomains", "excludedRequestDomains", "topDomains", "excludedTopDomains", "domains", "excludedDomains", "resourceTypes", "excludedResourceTypes", "requestMethods", "excludedRequestMethods", "domainType", "tabIds", "excludedTabIds", "responseHeaders", "excludedResponseHeaders"],
            updateDynamicRules: netRequest("updateDynamicRules"),
            updateSessionRules: netRequest("updateSessionRules"),
            getDynamicRules: netRequest("getDynamicRules"),
            getSessionRules: netRequest("getSessionRules"),
            updateEnabledRulesets: netRequest("updateEnabledRulesets"),
            getEnabledRulesets: netRequest("getEnabledRulesets"),
            updateStaticRules: netRequest("updateStaticRules"),
            getDisabledRuleIds: netRequest("getDisabledRuleIds"),
            getAvailableStaticRuleCount: netRequest("getAvailableStaticRuleCount"),
            isRegexSupported: netRequest("isRegexSupported"),
            getMatchedRules: netRequest("getMatchedRules"),
            setExtensionActionOptions: netRequest("setExtensionActionOptions"),
            testMatchOutcome: netRequest("testMatchOutcome"),
            onRuleMatchedDebug: inertEvent(),
        };

        // NB: Scripts that ask whether they run in a background page find it as chrome.extension.getBackgroundPage()
        //     would: in the page itself.
        if (context.isBackground) api.extension.getBackgroundPage = () => globalThis;
        if (context.isBackground) api.runtime.getBackgroundPage = callback => withCallback(Promise.resolve(globalThis), callback);
    }

    const messageResponse = (data, deliver) => {
        let answered = false;
        let keepOpen = false;
        const sendResponse = response => {
            if (answered) return;
            answered = true;
            call("runtime.reply", { replyId: data.replyId, responded: true, response: response === undefined ? null : JSON.parse(JSON.stringify(response)) }).catch(() => {});
        };
        for (const listener of listeners("runtime.message")) {
            let result;
            try {
                result = listener(data.message, data.sender ?? { id }, sendResponse);
            } catch (error) {
                report(error);
                continue;
            }
            if (result === true) keepOpen = true;
            else if (result && typeof result.then === "function") {
                keepOpen = true;
                result.then(
                    value => sendResponse(value),
                    error => {
                        if (answered) return;
                        answered = true;
                        call("runtime.reply", { replyId: data.replyId, responded: true, error: String((error && error.message) || error) }).catch(() => {});
                    }
                );
            }
        }
        if (!keepOpen && !answered) {
            answered = true;
            call("runtime.reply", { replyId: data.replyId, responded: false }).catch(() => {});
        }
        deliver();
    };

    Object.defineProperty(globalThis, "__dumangoExtensionEvent", {
        value: (name, payload) => {
            const data = JSON.parse(payload);
            // NB: Messages and ports go either to the extension's pages or to its content scripts.
            if (data.to && data.to !== context.kind) return 0;
            switch (name) {
                case "storage.changed":
                    fire("storage.changed", data.changes, data.area);
                    fire(`storage.${data.area}.changed`, data.changes);
                    return 0;
                case "runtime.message":
                    if (listeners("runtime.message").length === 0) return 0;
                    messageResponse(data, () => {});
                    return 1;
                case "port.connect": {
                    if (listeners("runtime.connect").length === 0) return 0;
                    const state = makePort(data.name, data.sender, "receiver", data.portId);
                    fire("runtime.connect", state.port);
                    return 1;
                }
                case "port.message": {
                    const state = ports.get(`${data.portId}:${data.side === "opener" ? "receiver" : "opener"}`);
                    if (state) fire(state.onMessage, data.message, state.port);
                    return 0;
                }
                case "port.disconnect": {
                    const state = ports.get(`${data.portId}:${data.side === "opener" ? "receiver" : "opener"}`);
                    if (state) state.closeFromOtherSide(data.error);
                    return 0;
                }
                case "event":
                    // Events of the browser, such as tabs.updated, with their arguments.
                    if (data.name === "tabs.updated" && data.args?.[1]?.status === "complete") fire("webNavigation.completed", { tabId: data.args[0], url: data.args[2]?.url ?? "", frameId: 0, parentFrameId: -1, timeStamp: Date.now() });
                    if (data.name === "tabs.updated" && data.args?.[1]?.status === "loading" && data.args?.[1]?.url) fire("webNavigation.committed", { tabId: data.args[0], url: data.args[1].url, frameId: 0, parentFrameId: -1, transitionType: "link", transitionQualifiers: [], timeStamp: Date.now() });
                    fire(data.name, ...(data.args ?? []));
                    return 0;
                default:
                    return 0;
            }
        },
    });

    // NB: A popup fits its page, as in Chrome: the page tells the browser the size of its body, and the browser sizes
    //     only the extension's own popup by it and ignores this for other pages.
    if (isPage && !context.isBackground && typeof ResizeObserver === "function") {
        let lastSize = "";
        let scheduled = false;
        const measure = () => {
            scheduled = false;
            const body = document.body;
            if (!body) return;
            // NB: The body's own box with its margins, as its height is its content's; nothing on the page changes.
            const style = getComputedStyle(body);
            const box = body.getBoundingClientRect();
            const width = Math.ceil(box.width + parseFloat(style.marginLeft || 0) + parseFloat(style.marginRight || 0));
            const height = Math.ceil(Math.max(box.height, body.scrollHeight) + parseFloat(style.marginTop || 0) + parseFloat(style.marginBottom || 0));
            const size = `${width}x${height}`;
            if (size === lastSize || width <= 0 || height <= 0) return;
            lastSize = size;
            call("popup.size", { width, height }).catch(() => {});
        };
        const schedule = () => {
            if (scheduled) return;
            scheduled = true;
            requestAnimationFrame(measure);
        };
        const observe = () => {
            schedule();
            new ResizeObserver(schedule).observe(document.body ?? document.documentElement);
        };
        if (document.readyState === "complete") observe();
        else globalThis.addEventListener("load", observe, { once: true });
    }

    // NB: A background service worker runs in the background page here. It finds the worker's members it uses most and
    //     hears install and activate once its scripts ran, as Chrome's worker would on a fresh start.
    if (context.isBackground && context.isServiceWorker) {
        const extendable = type => {
            const installEvent = new Event(type);
            installEvent.waitUntil = () => {};
            return installEvent;
        };
        const clients = {
            matchAll: () => Promise.resolve([]),
            get: () => Promise.resolve(undefined),
            claim: () => Promise.resolve(),
            openWindow: url => api.tabs.create({ url }).then(() => null),
        };
        const registration = { scope: `dumango-extension://${id}/`, active: { state: "activated" }, update: () => Promise.resolve(), unregister: () => Promise.resolve(false) };
        Object.defineProperty(globalThis, "clients", { value: clients, configurable: true });
        Object.defineProperty(globalThis, "registration", { value: registration, configurable: true });
        Object.defineProperty(globalThis, "skipWaiting", { value: () => Promise.resolve(), configurable: true, writable: true });
        globalThis.addEventListener("load", () => {
            globalThis.dispatchEvent(extendable("install"));
            globalThis.dispatchEvent(extendable("activate"));
        }, { once: true });
    }

    globalThis.chrome = api;
    globalThis.browser = api;
});
