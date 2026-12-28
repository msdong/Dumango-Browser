/*
 * Copyright (c) 2022-2026, Tim Flynn <trflynn89@ladybird.org>
 * Copyright (c) 2023, Jelle Raaijmakers <jelle@ladybird.org>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Badge.h>
#include <AK/Bitmap.h>
#include <AK/ByteBuffer.h>
#include <AK/ByteString.h>
#include <AK/Error.h>
#include <AK/Function.h>
#include <AK/HashMap.h>
#include <AK/HashTable.h>
#include <AK/LexicalPath.h>
#include <AK/NonnullRefPtr.h>
#include <AK/Optional.h>
#include <AK/OwnPtr.h>
#include <AK/RefCounted.h>
#include <AK/RefPtr.h>
#include <AK/ScopeGuard.h>
#include <AK/Span.h>
#include <AK/String.h>
#include <AK/StringView.h>
#include <AK/Utf16String.h>
#include <AK/Vector.h>
#include <LibDatabase/Forward.h>

struct sqlite3;
struct sqlite3_stmt;

namespace Database {

struct Migration {
    u32 version { 0 };

    // Executed first. May contain multiple statements.
    ByteString sql {};

    // Optional, runs after `sql`. Use this to bind placeholder values. Use
    // try_execute_statement to allow a failure to roll the migration transaction back.
    Function<ErrorOr<void>(Database&)> backfill {};
};

namespace Detail {

// Reject unsigned long on all platforms to keep binding behavior portable.
template<typename ValueType>
constexpr bool is_unsupported_unsigned_sql_integer_for_payload = IsUnsigned<ValueType> && !IsOneOf<ValueType, bool, u8, u16, u32>;

template<typename ValueType>
constexpr bool is_unsupported_unsigned_sql_integer_for_payload<Optional<ValueType>> = is_unsupported_unsigned_sql_integer_for_payload<ValueType>;

template<typename ValueType>
constexpr bool is_unsupported_unsigned_sql_integer = is_unsupported_unsigned_sql_integer_for_payload<RemoveCVReference<ValueType>>;
static_assert(is_unsupported_unsigned_sql_integer<u64> && is_unsupported_unsigned_sql_integer<unsigned long> && is_unsupported_unsigned_sql_integer<unsigned long long>);
static_assert(!is_unsupported_unsigned_sql_integer<u32> && !is_unsupported_unsigned_sql_integer<i64> && !is_unsupported_unsigned_sql_integer<bool>);
static_assert(is_unsupported_unsigned_sql_integer<Optional<u64>> && !is_unsupported_unsigned_sql_integer<Optional<u32>>);

template<typename ValueType>
consteval void assert_supported_placeholder()
{
    static_assert(!is_unsupported_unsigned_sql_integer<ValueType>,
        "SQLite INTEGER is signed; bind a validated u32/i64 or an explicitly encoded value");
}

}

class ResultRow;

class DATABASE_API Database : public RefCounted<Database> {
public:
    // https://www.sqlite.org/pragma.html#pragma_journal_mode
    enum class JournalMode {
        Delete,
        Truncate,
        Persist,
        Memory,
        WriteAheadLog,
        Off,
    };

    // https://www.sqlite.org/pragma.html#pragma_synchronous
    enum class Synchronous {
        Off,
        Normal,
        Full,
        Extra,
    };

    // https://www.sqlite.org/pragma.html#pragma_foreign_keys
    enum class ForeignKeys {
        No,
        Yes,
    };

    struct Options {
        JournalMode journal_mode { JournalMode::WriteAheadLog };
        Synchronous synchronous { Synchronous::Normal };
        ForeignKeys foreign_keys { ForeignKeys::No };
        // How long to wait for another process that uses the database, from opening it on.
        i32 busy_timeout_in_milliseconds { 0 };
    };

    // For a database written in the background: The process that had it before may still be writing its last changes to
    // a slow disk.
    static constexpr i32 PREVIOUS_WRITER_TIMEOUT_IN_MILLISECONDS = 5 * 60 * 1000;

    static ErrorOr<NonnullRefPtr<Database>> create_memory_backed(Options);
    static ErrorOr<NonnullRefPtr<Database>> create_memory_backed() { return create_memory_backed(Options {}); }
    static ErrorOr<NonnullRefPtr<Database>> create(ByteString const& directory, StringView name, Options);
    static ErrorOr<NonnullRefPtr<Database>> create(ByteString const& directory, StringView name) { return create(directory, name, Options {}); }
    ~Database();

    using OnResult = Function<ErrorOr<void>(StatementID)>;
    using OnResultRow = Function<ErrorOr<void>(ResultRow&)>;

    enum class StatementExecutionOutcome {
        Completed,
        Interrupted,
    };

    Optional<LexicalPath> const& database_path() const { return m_database_path; }

    Options const& options() const { return m_options; }

    ErrorOr<StatementID> prepare_statement(StringView statement);

    void execute_statement(StatementID statement_id, OnResult on_result)
    {
        VERIFY(bound_parameter_count(statement_id) == 0);
        execute_statement_internal(statement_id, move(on_result));
    }

    template<typename... PlaceholderValues>
    void execute_statement(StatementID statement_id, OnResult on_result, PlaceholderValues&&... placeholder_values)
    {
        (Detail::assert_supported_placeholder<PlaceholderValues>(), ...);
        int index = 1;
        (apply_placeholder(statement_id, index++, forward<PlaceholderValues>(placeholder_values)), ...);

        VERIFY(bound_parameter_count(statement_id) == index - 1);
        execute_statement_internal(statement_id, move(on_result));
    }

    // Unlike execute_statement(), this treats sqlite3_interrupt() as an expected outcome. Other SQL
    // errors remain fatal, matching execute_statement().
    template<typename... PlaceholderValues>
    StatementExecutionOutcome execute_interruptible_statement(StatementID statement_id, OnResult on_result, PlaceholderValues&&... placeholder_values)
    {
        (Detail::assert_supported_placeholder<PlaceholderValues>(), ...);
        int index = 1;
        (apply_placeholder(statement_id, index++, forward<PlaceholderValues>(placeholder_values)), ...);

        VERIFY(bound_parameter_count(statement_id) == index - 1);
        return execute_interruptible_statement_internal(statement_id, move(on_result));
    }

    // From here on execute_write() writes on a thread of its own, over a connection of its own, so that this thread
    // never waits for the disk to write. Everything that writes to the file has to use execute_write() then. Does nothing
    // for a database in memory, which stays with writing at once.
    ErrorOr<void> start_writing_in_background();

    // Runs a statement that returns nothing, in the background once start_writing_in_background() was called: Until it is
    // done, statements of this connection do not see what it changes. Returns a number that on_writes_finished gets once
    // this and all earlier writes are done, or zero if it is done already. In the background, a write that fails is
    // logged and lost.
    template<typename... PlaceholderValues>
    u64 execute_write(StatementID statement_id, PlaceholderValues const&... placeholder_values)
    {
        (Detail::assert_supported_placeholder<PlaceholderValues>(), ...);
        static_assert((!IsOneOf<PlaceholderValues, Bytes, ReadonlyBytes> && ...), "A write in the background has to own its values");
        if (!m_background_writer) {
            execute_statement(statement_id, {}, placeholder_values...);
            return 0;
        }
        VERIFY(bound_parameter_count(statement_id) == sizeof...(PlaceholderValues));
        return enqueue_write(statement_id, (size_t { 0 } + ... + size_of_value(placeholder_values)), [... values = placeholder_values](Database& database, StatementID own_statement_id) -> ErrorOr<void> {
            return database.try_execute_statement(own_statement_id, {}, values...);
        });
    }

    // Waits for the disk until every write asked for so far is done.
    void wait_for_writes();

    // Whether any database of this process has something left to write in the background. May be called on any thread.
    static bool has_unwritten_changes();

    // Called on the event loop that started the writing in the background, some time after writes are done.
    Function<void(u64 last_finished_write)> on_writes_finished;

    // Whether the last failure was due to another connection using the database.
    bool last_error_was_busy() const;

    // SQLite permits this to be called from another thread. The caller must keep this Database alive
    // until interrupt() returns.
    void interrupt();

    template<typename ValueType>
    requires(!Detail::is_unsupported_unsigned_sql_integer<ValueType>)
    ValueType result_column(StatementID, int column);

    // Checked reads reject SQLite coercions; bounded reads also reject oversized cells before copying.
    enum class ColumnReadError {
        WrongType,
        TooLarge,
    };
    ErrorOr<i64, ColumnReadError> result_i64_checked(StatementID, int column);

    // Borrow the current row's storage; ResultRow controls the lifetime.
    ErrorOr<StringView, ColumnReadError> result_text_column_bounded(Badge<ResultRow>, StatementID, int column, size_t max_bytes);
    ErrorOr<ReadonlyBytes, ColumnReadError> result_blob_column_bounded(Badge<ResultRow>, StatementID, int column, size_t max_bytes);

    // Aggregates such as MAX() yield NULL over zero rows even when the schema stores no NULLs.
    bool result_column_is_null(Badge<ResultRow>, StatementID, int column);

    template<typename BindCallback>
    ErrorOr<void> try_execute_bound_statement(StatementID statement_id, BindCallback&& bind_all, OnResultRow on_result = {})
    {
        ScopeGuard clear_on_exit = [&] { clear_bound_parameters(statement_id); };
        auto bind = [&](StringView name, auto const& value) -> ErrorOr<void> {
            Detail::assert_supported_placeholder<decltype(value)>();
            return bind_parameter(statement_id, name, value);
        };
        TRY(bind_all(bind));
        return try_step_bound_statement(statement_id, move(on_result));
    }

    template<typename T, typename BindCallback, typename ReadCallback>
    ErrorOr<T> try_execute_bound_statement_one(StatementID statement_id, BindCallback&& bind_all, ReadCallback&& read_row)
    {
        Optional<T> result;
        TRY(try_execute_bound_statement(statement_id, forward<BindCallback>(bind_all), [&](ResultRow& row) -> ErrorOr<void> {
            if (result.has_value())
                return Error::from_string_literal("Statement returned more than one row");
            result = TRY(read_row(row));
            return {};
        }));
        if (!result.has_value())
            return Error::from_string_literal("Statement returned no rows");
        return result.release_value();
    }

    // https://www.sqlite.org/lang_returning.html
    // DML RETURNING performs every change and buffers all output during the first step,
    // so a result-row budget cannot bound its work.
    template<typename BindCallback>
    ErrorOr<void> try_execute_bound_statement(StatementID statement_id, size_t maximum_rows, BindCallback&& bind_all, OnResultRow on_result)
    {
        size_t row_count = 0;
        return try_execute_bound_statement(statement_id, forward<BindCallback>(bind_all), [&](ResultRow& row) -> ErrorOr<void> {
            if (row_count == maximum_rows)
                return Error::from_string_literal("Statement returned more rows than the caller allowed");
            ++row_count;
            return on_result(row);
        });
    }

    template<typename T, typename BindCallback, typename ReadCallback>
    ErrorOr<Vector<T>> try_collect_bound_statement(StatementID statement_id, size_t maximum_rows, BindCallback&& bind_all, ReadCallback&& read_row)
    {
        Vector<T> rows;
        TRY(try_execute_bound_statement(statement_id, maximum_rows, forward<BindCallback>(bind_all), [&](ResultRow& row) -> ErrorOr<void> {
            TRY(rows.try_append(TRY(read_row(row))));
            return {};
        }));
        return rows;
    }

    // The budget counts result rows, not distinct values.
    template<typename T, typename BindCallback, typename ReadCallback>
    ErrorOr<HashTable<T>> try_collect_bound_statement_set(StatementID statement_id, size_t maximum_rows, BindCallback&& bind_all, ReadCallback&& read_row)
    {
        HashTable<T> values;
        TRY(try_execute_bound_statement(statement_id, maximum_rows, forward<BindCallback>(bind_all), [&](ResultRow& row) -> ErrorOr<void> {
            TRY(values.try_set(TRY(read_row(row))));
            return {};
        }));
        return values;
    }

    ErrorOr<int> result_column_index(StatementID, StringView name);

    ErrorOr<void> execute_raw(ByteString const& sql);

    ErrorOr<void> transaction(Function<ErrorOr<void>()> callback);

    // Error-returning sibling of execute_statement, for callers that must handle failures
    // (e.g. migration backfills, which roll the migration transaction back) instead of
    // aborting the process.
    template<typename... PlaceholderValues>
    ErrorOr<void> try_execute_statement(StatementID statement_id, OnResult on_result, PlaceholderValues&&... placeholder_values)
    {
        (Detail::assert_supported_placeholder<PlaceholderValues>(), ...);
        if constexpr (sizeof...(PlaceholderValues) > 0) {
            int index = 1;
            Optional<Error> bind_error;

            auto bind = [&](auto const& value) {
                if (bind_error.has_value())
                    return;
                if (auto result = try_apply_placeholder(statement_id, index++, value); result.is_error())
                    bind_error = result.release_error();
            };
            (bind(forward<PlaceholderValues>(placeholder_values)), ...);

            if (bind_error.has_value())
                return bind_error.release_value();
        }

        VERIFY(bound_parameter_count(statement_id) == sizeof...(PlaceholderValues));
        return try_execute_statement_internal(statement_id, move(on_result));
    }

    // Brings the named store's schema to the latest version by replaying, in order, every
    // migration newer than the version recorded for it in the SchemaVersions table. Shipped
    // migration text is immutable; schema changes append a new version. Baseline (first)
    // migrations use CREATE ... IF NOT EXISTS so pre-versioning databases adopt them as a
    // no-op; later migrations must not.
    ErrorOr<MigrationOutcome> migrate(StringView store_name, ReadonlySpan<Migration> migrations, MigrationMode = MigrationMode::Apply);

    ErrorOr<bool> table_exists(StringView table);

    // The version recorded for the store in SchemaVersions, or empty if it has none yet.
    ErrorOr<Optional<u32>> schema_version(StringView store);

    // https://www.sqlite.org/c3ref/busy_timeout.html
    ErrorOr<void> set_busy_timeout(i32 milliseconds);

private:
    static ErrorOr<NonnullRefPtr<Database>> create(sqlite3*, Options, Optional<LexicalPath> database_path = {});
    Database(sqlite3*, Optional<LexicalPath> database_path);

    ErrorOr<JournalMode> set_journal_mode_pragma(JournalMode);
    ErrorOr<void> set_synchronous_pragma(Synchronous);
    ErrorOr<void> set_foreign_keys_pragma(ForeignKeys);

    template<typename ValueType>
    static size_t size_of_value(ValueType const& value)
    {
        if constexpr (IsSame<ValueType, String> || IsSame<ValueType, ByteString>)
            return sizeof(ValueType) + value.bytes().size();
        else if constexpr (IsSame<ValueType, Utf16String>)
            return sizeof(ValueType) + value.length_in_code_units() * (value.has_ascii_storage() ? 1 : 2);
        else if constexpr (IsSame<ValueType, ByteBuffer>)
            return sizeof(ValueType) + value.size();
        else
            return sizeof(ValueType);
    }
    u64 enqueue_write(StatementID, size_t size, Function<ErrorOr<void>(Database&, StatementID)>);

    void execute_statement_internal(StatementID, OnResult);
    StatementExecutionOutcome execute_interruptible_statement_internal(StatementID, OnResult);
    ErrorOr<void> try_execute_statement_internal(StatementID, OnResult);

    int bound_parameter_count(StatementID);

    template<typename ValueType>
    void apply_placeholder(StatementID statement_id, int index, ValueType const& value);

    template<typename ValueType>
    ErrorOr<void> try_apply_placeholder(StatementID statement_id, int index, ValueType const& value);

    template<typename ValueType>
    ErrorOr<void> bind_parameter(StatementID statement_id, StringView name, ValueType const& value);
    ErrorOr<void> try_step_bound_statement(StatementID, OnResultRow);
    void clear_bound_parameters(StatementID statement_id);

    class Transaction {
    public:
        explicit Transaction(Database& database)
            : m_database(database)
        {
        }
        ~Transaction();

        Transaction(Transaction&&) = delete;
        Transaction(Transaction const&) = delete;
        Transaction& operator=(Transaction&&) = delete;
        Transaction& operator=(Transaction const&) = delete;

        ErrorOr<void> begin();
        ErrorOr<void> commit();

    private:
        Database& m_database;
        bool m_active { false };
    };

    struct PreparedStatement {
        sqlite3_stmt* statement { nullptr };
        Bitmap bound_parameters;
        // Clear cached, owned column names after SQLite reprepares the statement; duplicate names map to -1.
        HashMap<ByteString, int> result_column_indices {};
        int result_column_generation { -1 };
    };

    ALWAYS_INLINE PreparedStatement& prepared_statement(StatementID statement_id)
    {
        VERIFY(statement_id < m_prepared_statements.size());
        return m_prepared_statements[statement_id];
    }

    Optional<LexicalPath> m_database_path;
    Options m_options;
    sqlite3* m_database { nullptr };
    Vector<PreparedStatement> m_prepared_statements;
    Optional<StatementID> m_table_exists_statement;
    Optional<StatementID> m_schema_version_statement;

    struct WriteNotifier;
    RefPtr<WriteNotifier> m_write_notifier;
    OwnPtr<BackgroundWriter> m_background_writer;
};

}
