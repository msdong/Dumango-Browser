/*
 * Copyright (c) 2027, Goozerin <goozerin@mailbox.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Optional.h>
#include <AK/Time.h>
#include <AK/Vector.h>
#include <LibGC/CellAllocator.h>
#include <LibGC/Ptr.h>
#include <LibWeb/CSS/FontComputer.h>
#include <LibWeb/CSS/FontFaceState.h>
#include <LibWeb/Forward.h>

namespace Web::CSS {

// Loads the web fonts of a document that are at hand in the HTTP cache before its first layout.
//
// A web font is only loaded once layout meets a character it is used for. On a page visited before, that is too late:
// the fonts are in the cache, so the first paint waits for them, and everything is laid out again once they are there.
// A font is only in the cache of a site if a page of that site has used it, so the ones that are there and still fresh
// are loaded as soon as the style sheet that declares them is, and the first layout has them. Fonts that are not in the
// cache are left alone, and load as before once they are used.
//
// No FontFace shows any of this: each stays "unloaded" until layout or a script asks for it, and then shares the load.
class CachedFontPreparation final : public GC::Cell {
    GC_CELL(CachedFontPreparation, GC::Cell);
    GC_DECLARE_ALLOCATOR(CachedFontPreparation);

public:
    explicit CachedFontPreparation(DOM::Document&);
    virtual ~CachedFontPreparation() override;

    void prepare(ReadonlySpan<NonnullRefPtr<FontFaceState>>);

    // Whether the first layout had better wait a moment for fonts that are about to be there.
    [[nodiscard]] bool first_layout_should_wait() const;

private:
    virtual void visit_edges(Visitor&) override;

    struct Candidate {
        Vector<FontLoader::Source> sources;
        RefPtr<StyleSheetState> style_sheet;
    };
    struct Lookup {
        u64 id { 0 };
        Vector<Candidate> candidates;
    };

    void did_look_up(u64 lookup_id, ReadonlySpan<u32> fresh_indices);
    void request_first_layout();

    GC::Ref<DOM::Document> m_document;
    Vector<GC::Ref<FontLoader>> m_loaders;
    Vector<Lookup> m_lookups;
    u64 m_next_lookup_id { 0 };
    size_t m_looked_up_font_count { 0 };
    Optional<MonotonicTime> m_started_at;
    GC::Ptr<Platform::Timer> m_wait_timer;
};

}
