/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

// The passwords, passkeys and addresses each have a segment of their own, as do the master password and the backups,
// so that each one fits on the page without long scrolling. The segment shown stays while the settings are open.

const segments = [...document.querySelectorAll("#tab-passwords .credentials-segment")];
const panels = [...document.querySelectorAll("#tab-passwords .credentials-card[data-segment]")];

function showSegment(name, { focus = false } = {}) {
    if (!segments.some(segment => segment.dataset.segment === name)) name = "passwords";
    for (const segment of segments) {
        const selected = segment.dataset.segment === name;
        segment.setAttribute("aria-selected", selected ? "true" : "false");
        segment.tabIndex = selected ? 0 : -1;
        if (selected && focus) segment.focus();
    }
    for (const panel of panels) panel.hidden = panel.dataset.segment !== name;
}

for (const segment of segments) {
    segment.addEventListener("click", () => showSegment(segment.dataset.segment));
    // The arrow keys move between the segments, as in a row of tabs.
    segment.addEventListener("keydown", event => {
        const index = segments.indexOf(segment);
        let next = null;
        if (event.key === "ArrowRight") next = segments[(index + 1) % segments.length];
        else if (event.key === "ArrowLeft") next = segments[(index - 1 + segments.length) % segments.length];
        else if (event.key === "Home") next = segments[0];
        else if (event.key === "End") next = segments[segments.length - 1];
        if (!next) return;
        event.preventDefault();
        showSegment(next.dataset.segment, { focus: true });
    });
}

// Each segment shows how many entries it holds, as the card's own counter says.
for (const count of document.querySelectorAll("#tab-passwords [data-count-of]")) {
    const source = document.getElementById(count.dataset.countOf);
    if (!source) continue;
    const update = () => {
        count.textContent = source.textContent.trim();
    };
    new MutationObserver(update).observe(source, { childList: true, characterData: true, subtree: true });
    update();
}

// A hint about the master password leads to its segment.
document.querySelector("#passwords-protection-warning-button")?.addEventListener("click", () => {
    showSegment("security");
    const input = document.querySelector("#master-password-input");
    input?.focus();
});

// Other parts of the settings can open a segment by its name.
document.addEventListener("ShowCredentialsSegment", event => showSegment(event.detail));

showSegment("passwords");
