/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Vector.h>
#include <LibDatabase/Database.h>
#include <LibWebView/CookieJar.h>

namespace WebView {

// An interaction is written at most this often for each site, so that typing on a page does not write to disk.
static constexpr auto top_level_interaction_storage_interval = AK::Duration::from_seconds(60 * 60);

ErrorOr<void> CookieJar::prepare_top_level_interaction_statements(Database::Database& database, Statements& statements)
{
    // NB: As the grants, the interactions live in a table of their own, which an earlier version simply ignores.
    auto create_table = TRY(database.prepare_statement("CREATE TABLE IF NOT EXISTS TopLevelInteractions (site TEXT PRIMARY KEY, interacted_at INTEGER);"sv));
    database.execute_statement(create_table, {});
    statements.insert_top_level_interaction = TRY(database.prepare_statement("INSERT OR REPLACE INTO TopLevelInteractions (site, interacted_at) VALUES (?, ?);"sv));
    statements.delete_top_level_interaction = TRY(database.prepare_statement("DELETE FROM TopLevelInteractions WHERE site = ?;"sv));
    statements.select_top_level_interactions = TRY(database.prepare_statement("SELECT site, interacted_at FROM TopLevelInteractions;"sv));
    return {};
}

void CookieJar::load_top_level_interactions()
{
    auto& database = *m_persisted_storage->database;
    auto oldest = UnixDateTime::now() - TOP_LEVEL_INTERACTION_LIFETIME;
    Vector<String> expired_sites;
    database.execute_statement(m_persisted_storage->statements.select_top_level_interactions, [&](auto statement_id) -> ErrorOr<void> {
        auto site = database.result_column<String>(statement_id, 0);
        auto interacted_at = database.result_column<UnixDateTime>(statement_id, 1);
        if (interacted_at <= oldest) {
            expired_sites.append(move(site));
            return {};
        }
        m_top_level_interactions.set(move(site), { interacted_at, interacted_at, true });
        return {};
    });
    for (auto const& site : expired_sites)
        database.execute_statement(m_persisted_storage->statements.delete_top_level_interaction, {}, site);
}

void CookieJar::record_top_level_interaction(String const& site, StorageAccessGrantLasts lasts)
{
    if (site.is_empty())
        return;

    auto now = UnixDateTime::now();
    auto persistent = lasts == StorageAccessGrantLasts::Yes && m_persisted_storage.has_value();
    auto& interaction = m_top_level_interactions.ensure(site, [&] { return TopLevelInteraction { now, {}, false }; });
    interaction.interacted_at = now;

    // NB: An interaction in a private window does not make one of the regular session last.
    if (!persistent)
        return;
    if (interaction.persistent && now - interaction.stored_at < top_level_interaction_storage_interval)
        return;
    interaction.persistent = true;
    interaction.stored_at = now;
    m_persisted_storage->database->execute_statement(m_persisted_storage->statements.insert_top_level_interaction, {}, site, now);
}

bool CookieJar::had_top_level_interaction(String const& site) const
{
    auto interaction = m_top_level_interactions.get(site);
    return interaction.has_value() && UnixDateTime::now() - interaction->interacted_at < TOP_LEVEL_INTERACTION_LIFETIME;
}

void CookieJar::forget_top_level_interactions(Function<bool(StringView site, TopLevelInteraction const&)> const& should_forget)
{
    Vector<String> sites_to_forget;
    for (auto const& [site, interaction] : m_top_level_interactions) {
        if (should_forget(site, interaction))
            sites_to_forget.append(site);
    }

    for (auto const& site : sites_to_forget) {
        auto interaction = m_top_level_interactions.take(site);
        if (interaction.has_value() && interaction->persistent && m_persisted_storage.has_value())
            m_persisted_storage->database->execute_statement(m_persisted_storage->statements.delete_top_level_interaction, {}, site);
    }
}

}
