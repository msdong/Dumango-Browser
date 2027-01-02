/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "HeadlessTest.h"
#include <AK/LexicalPath.h>
#include <LibCore/File.h>
#include <LibFileSystem/FileSystem.h>
#include <LibGfx/SystemTheme.h>
#include <LibTest/TestCase.h>
#include <LibURL/URL.h>
#include <LibWebView/Application.h>
#include <LibWebView/CanonicalTraversable.h>
#include <LibWebView/HeadlessWebView.h>
#include <LibWebView/HistoryOperationAuthorization.h>
#include <LibWebView/Utilities.h>
#include <LibWebView/WebContentClient.h>
#include <LibWebView/WebContentPage.h>

namespace {

class TestApplication : public Test::HeadlessApplication {
    WEB_VIEW_APPLICATION(TestApplication)

public:
    explicit TestApplication(Optional<ByteString> ladybird_binary_path)
        : Test::HeadlessApplication(move(ladybird_binary_path))
    {
    }

    virtual void create_platform_options(WebView::BrowserOptions& browser_options, WebView::RequestServerOptions&, WebView::WebContentOptions& web_content_options) override
    {
        browser_options.headless_mode = WebView::HeadlessMode::Test;
        browser_options.disable_sql_database = WebView::DisableSQLDatabase::Yes;
        web_content_options.is_test_mode = WebView::IsTestMode::No;
    }
};

}

// The pages of a tab share its session history. The process of a frame must not remove the nested history of a frame that
// another process's document contains, nor close the tab or move it past the checks for the documents of others.
TEST_CASE(frames_cannot_change_the_history_of_other_frames)
{
    Test::HeadlessTestEnvironment environment { "TestHistoryOperationAuthorization"sv };
    auto app = TRY_OR_FAIL(environment.create_application<TestApplication>());

    auto theme_path = LexicalPath::join(WebView::s_ladybird_resource_root, "themes"sv, "Default.ini"sv);
    auto theme = TRY_OR_FAIL(Gfx::load_system_theme(theme_path.string()));

    auto directory = TRY_OR_FAIL(FileSystem::real_path(environment.directory()));
    auto path = LexicalPath::join(directory, "frames.html"sv).string();
    {
        auto file = TRY_OR_FAIL(Core::File::open(path, Core::File::OpenMode::Write));
        TRY_OR_FAIL(file->write_until_depleted("<iframe sandbox srcdoc=attacker></iframe><iframe srcdoc=victim></iframe>"sv));
    }

    auto view = WebView::HeadlessWebView::create(theme, { 800, 600 });
    view->load_from_browser_ui(URL::create_with_file_scheme(path).release_value());

    auto& traversable = view->traversable();
    auto const& history = traversable.session_history();
    auto host_of = [](WebView::CanonicalNavigable& navigable) { return navigable.active_document().host(); };
    auto frames_are_ready = [&] {
        if (traversable.children().size() != 2)
            return false;
        for (auto const& child : traversable.children()) {
            if (child->active_document().creation_url() != URL::about_srcdoc() || !host_of(*child) || !history.has_nested_history(child->id()))
                return false;
        }
        return host_of(*traversable.children()[0]) != host_of(traversable);
    };
    Core::EventLoop::current().spin_until(move(frames_are_ready));

    auto const& attacker = *traversable.children()[0];
    auto const& victim = *traversable.children()[1];
    auto attacker_page = host_of(*traversable.children()[0]);
    auto parent_page = host_of(traversable);
    auto victim_id = victim.id();
    auto parent_document_state_id = traversable.active_session_history_entry()->document_state->id;

    Web::NavigableDestructionHistoryOperationParameters destroy_victim { traversable.id(), parent_document_state_id, victim_id };
    EXPECT(!WebView::may_request_history_operation(*attacker_page, destroy_victim));
    EXPECT(WebView::may_request_history_operation(*parent_page, destroy_victim));

    // Once a frame is gone, only the page holding the document it was in may remove its history.
    Web::NavigableDestructionHistoryOperationParameters destroy_removed_frame { traversable.id(), parent_document_state_id, { 1234, 5678 } };
    EXPECT(!WebView::may_request_history_operation(*attacker_page, destroy_removed_frame));
    EXPECT(WebView::may_request_history_operation(*parent_page, destroy_removed_frame));

    Web::NavigableCreationHistoryOperationParameters create_victim { traversable.id(), victim_id };
    EXPECT(!WebView::may_request_history_operation(*attacker_page, create_victim));
    EXPECT(WebView::may_request_history_operation(*parent_page, create_victim));

    EXPECT(!WebView::may_request_history_operation(*attacker_page, Web::CloseTopLevelTraversableHistoryOperationParameters {}));
    EXPECT(WebView::may_request_history_operation(*parent_page, Web::CloseTopLevelTraversableHistoryOperationParameters {}));

    auto resume = [](Web::HTML::CrossProcessId navigable_id) {
        return Web::ResumeTraverseHistoryOperationParameters { navigable_id, 0, Web::HTML::UserNavigationInvolvement::None };
    };
    EXPECT(!WebView::may_request_history_operation(*attacker_page, resume(victim_id)));
    EXPECT(!WebView::may_request_history_operation(*attacker_page, resume(traversable.id())));
    EXPECT(WebView::may_request_history_operation(*attacker_page, resume(attacker.id())));

    // The message itself changes nothing either.
    auto& attacker_stub = static_cast<WebContentClientStub&>(attacker_page->client());
    attacker_stub.request_history_operation(attacker_page->id(), { 4321, 1 }, destroy_victim);
    EXPECT(history.has_nested_history(victim_id));

    // The document that contains the frame removes it, along with its history.
    view->run_javascript("document.querySelectorAll('iframe')[1].remove()"_string);
    Core::EventLoop::current().spin_until([&] { return !history.has_nested_history(victim_id); });
    EXPECT(history.has_nested_history(attacker.id()));
}
