/*
 * Copyright (c) 2022, Ben Abraham <ben.d.abraham@gmail.com>
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/RefCounted.h>
#include <AK/Weakable.h>
#include <LibJS/Console.h>
#include <LibWeb/Export.h>

namespace Web::HTML {

// NOTE: Temporary class to handle console messages from inside Workers

class WEB_API WorkerDebugConsoleClient final : public JS::ConsoleClient {
    GC_CELL(WorkerDebugConsoleClient, JS::ConsoleClient);
    GC_DECLARE_ALLOCATOR(WorkerDebugConsoleClient);

public:
    virtual void clear() override;
    virtual void end_group() override;
    // NB: Nothing shows a worker's console tables, which only reach the debug log.
    virtual bool shows_tables() const override { return false; }
    virtual JS::ThrowCompletionOr<JS::Value> printer(JS::Console::LogLevel log_level, PrinterArguments arguments) override;

private:
    WorkerDebugConsoleClient(JS::Console& console);

    int m_group_stack_depth { 0 };
};

} // namespace Web::HTML
