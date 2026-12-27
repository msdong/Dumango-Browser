/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// Applies the cosmetic rules of a page that CSS cannot express, such as `##div:has-text(Anzeige)` or `##.ad:remove()`.
// Each filter is a list of operators, the first of which is usually a CSS selector, and an optional action. The rules
// are applied as the page is parsed and again as the DOM changes, at most every 100 ms and for a small part of the time.
function dumangoProcedural(filters) {
    const self = globalThis;
    const RegExp_test = self.RegExp.prototype.test;
    const Reflect_apply = self.Reflect.apply;
    // NB: Pages replace these with versions of their own, which this must neither depend on nor slow down.
    const setTimer = self.setTimeout.bind(self);
    const now = self.performance.now.bind(self.performance);

    const regexFrom = (text, flags = "") => {
        const match = /^\/(.+)\/([gimsu]*)$/.exec(text);
        try {
            if (match !== null) return new self.RegExp(match[1], match[2] || flags);
        } catch {
            return null;
        }
        return null;
    };
    const textMatcher = text => {
        const regex = regexFrom(text);
        if (regex !== null) return value => Reflect_apply(RegExp_test, regex, [value]);
        return value => value.includes(text);
    };
    // A value that is not a regular expression must match whole; `*` within it stands for anything.
    const valueMatcher = text => {
        const regex = regexFrom(text);
        if (regex !== null) return value => Reflect_apply(RegExp_test, regex, [value]);
        const pattern = new self.RegExp("^" + text.replace(/[.+?^${}()|[\]\\]/g, "\\$&").replace(/\*/g, ".*") + "$");
        return value => Reflect_apply(RegExp_test, pattern, [value]);
    };
    const unquote = text => {
        text = text.trim();
        if (text.length >= 2 && ((text.startsWith('"') && text.endsWith('"')) || (text.startsWith("'") && text.endsWith("'"))))
            return text.slice(1, -1);
        return text;
    };

    // CSS after an operator continues from the elements found so far: with a combinator or a space it selects their
    // descendants or siblings, otherwise it narrows them down.
    const relative = (element, selector) => {
        const descendant = /^\s/.test(selector);
        selector = selector.trim();
        try {
            if (!descendant && !/^[>+~]/.test(selector)) return element.matches(selector) ? [element] : [];
            if (selector.startsWith("+") || selector.startsWith("~")) {
                const rest = selector.slice(1).trim();
                const result = [];
                for (let sibling = element.nextElementSibling; sibling !== null; sibling = sibling.nextElementSibling) {
                    if (sibling.matches(rest)) result.push(sibling);
                    if (selector.startsWith("+")) break;
                }
                return result;
            }
            return Array.from(element.querySelectorAll(":scope " + selector));
        } catch {
            return [];
        }
    };

    const compileOperator = operator => {
        const argument = operator.arg === undefined ? "" : String(operator.arg);
        switch (operator.type) {
        case "css-selector":
            return { select: elements => elements === null ? Array.from(document.querySelectorAll(argument)) : elements.flatMap(element => relative(element, argument)) };
        case "has-text": {
            const matches = textMatcher(argument);
            return { filter: element => matches(element.textContent) };
        }
        case "min-text-length": {
            const length = parseInt(argument, 10) || 0;
            return { filter: element => element.textContent.length >= length };
        }
        case "matches-path": {
            const matches = textMatcher(argument);
            return { page: matches };
        }
        case "matches-attr": {
            const equals = argument.search(/=(?=(?:[^"]*"[^"]*")*[^"]*$)/);
            const name = valueMatcher(unquote(equals === -1 ? argument : argument.slice(0, equals)));
            const value = equals === -1 ? null : valueMatcher(unquote(argument.slice(equals + 1)));
            return {
                filter: element => {
                    for (const attribute of element.attributes) {
                        if (name(attribute.name) && (value === null || value(attribute.value))) return true;
                    }
                    return false;
                },
            };
        }
        case "matches-css":
        case "matches-css-before":
        case "matches-css-after": {
            const colon = argument.indexOf(":");
            if (colon === -1) return null;
            const property = argument.slice(0, colon).trim();
            const matches = valueMatcher(argument.slice(colon + 1).trim());
            const pseudo = operator.type === "matches-css-before" ? "::before" : operator.type === "matches-css-after" ? "::after" : null;
            return { filter: element => matches(getComputedStyle(element, pseudo).getPropertyValue(property)) };
        }
        case "upward": {
            const count = /^\d+$/.test(argument) ? parseInt(argument, 10) : null;
            return {
                map: element => {
                    if (count !== null) {
                        let ancestor = element;
                        for (let index = 0; index < count && ancestor !== null; ++index) ancestor = ancestor.parentElement;
                        return ancestor;
                    }
                    try {
                        return element.parentElement ? element.parentElement.closest(argument) : null;
                    } catch {
                        return null;
                    }
                },
            };
        }
        case "xpath":
            return {
                select: elements => {
                    const result = [];
                    if (typeof document.evaluate !== "function") return result;
                    for (const context of elements === null ? [document] : elements) {
                        try {
                            const snapshot = document.evaluate(argument, context, null, XPathResult.ORDERED_NODE_SNAPSHOT_TYPE, null);
                            for (let index = 0; index < snapshot.snapshotLength; ++index) {
                                const node = snapshot.snapshotItem(index);
                                if (node instanceof Element) result.push(node);
                            }
                        } catch {}
                    }
                    return result;
                },
            };
        default:
            return null;
        }
    };

    // `*` before CSS that continues from it, such as ` div.ad`, is one selector with it. Looking for the rest below each
    // element of the page on its own would take time that grows with the square of its size.
    const joinUniversal = selector => {
        const [first, second] = selector;
        if (selector.length < 2 || first.type !== "css-selector" || second.type !== "css-selector") return selector;
        if (String(first.arg).trim() !== "*" || !/^[\s>+~]/.test(String(second.arg))) return selector;
        return [{ type: "css-selector", arg: "* " + String(second.arg).trim() }, ...selector.slice(2)];
    };

    const compiled = [];
    for (const filter of filters) {
        if (!filter || !Array.isArray(filter.selector) || filter.selector.length === 0) continue;
        // The address is the same for every element, so it decides once whether the filter applies to the page at all.
        const isPageOperator = operator => operator.type === "matches-path";
        const pageOperators = filter.selector.filter(isPageOperator).map(compileOperator);
        const operators = joinUniversal(filter.selector.filter(operator => !isPageOperator(operator))).map(compileOperator);
        if (operators.some(operator => operator === null)) continue;
        compiled.push({ pageOperators, operators, action: filter.action || null });
    }
    if (compiled.length === 0) return;

    const select = operators => {
        let elements = null;
        for (const operator of operators) {
            if (operator.select) {
                elements = operator.select(elements);
            } else {
                if (elements === null) elements = Array.from(document.querySelectorAll("*"));
                if (operator.filter) elements = elements.filter(operator.filter);
                else elements = elements.map(operator.map).filter(element => element instanceof Element);
            }
            if (elements.length === 0) return elements;
        }
        if (elements === null) elements = Array.from(document.querySelectorAll("*"));
        return Array.from(new Set(elements));
    };

    // Each filter acts on an element once, so that its own change to the element does not make it act again.
    const applied = new WeakMap();
    const apply = (element, action, index) => {
        if (element === document.documentElement || element === document.body) return;
        let done = applied.get(element);
        if (done === undefined) {
            done = new Set();
            applied.set(element, done);
        }
        if (done.has(index)) return;
        done.add(index);
        if (action === null) {
            element.style.setProperty("display", "none", "important");
            return;
        }
        switch (action.type) {
        case "remove":
            element.remove();
            break;
        case "style":
            for (const declaration of String(action.arg).split(";")) {
                const colon = declaration.indexOf(":");
                if (colon === -1) continue;
                const property = declaration.slice(0, colon).trim();
                let value = declaration.slice(colon + 1).trim();
                const important = /!important$/.test(value);
                if (important) value = value.replace(/\s*!important$/, "");
                if (/url\(|expression\(/i.test(value)) continue;
                element.style.setProperty(property, value, important ? "important" : "");
            }
            break;
        case "remove-attr":
            element.removeAttribute(String(action.arg));
            break;
        case "remove-class":
            element.classList.remove(String(action.arg));
            break;
        }
    };

    const run = () => {
        const path = location.pathname + location.search;
        compiled.forEach(({ pageOperators, operators, action }, index) => {
            if (!pageOperators.every(operator => operator.page(path))) return;
            let elements;
            try {
                elements = select(operators);
            } catch {
                return;
            }
            for (const element of elements) {
                try {
                    apply(element, action, index);
                } catch {}
            }
        });
    };

    let timer;
    let delay = 100;
    const schedule = () => {
        if (timer === undefined) timer = setTimer(() => {
            timer = undefined;
            const start = now();
            run();
            // On a page where this takes long, it leaves the page at least nine tenths of the time.
            delay = Math.min(Math.max((now() - start) * 9, 100), 2000);
        }, delay);
    };
    const start = () => {
        run();
        new MutationObserver(schedule).observe(document, { childList: true, subtree: true, attributes: true, characterData: true });
    };
    if (document.readyState === "loading") {
        // The parser adds the page bit by bit; the observer picks up each part.
        if (document.documentElement) start();
        else self.EventTarget.prototype.addEventListener.call(document, "DOMContentLoaded", start, { once: true });
    } else {
        start();
    }
}
