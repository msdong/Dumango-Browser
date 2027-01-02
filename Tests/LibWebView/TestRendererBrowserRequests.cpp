/*
 * Copyright (c) 2027-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "HeadlessTest.h"
#include <AK/LexicalPath.h>
#include <LibGfx/SystemTheme.h>
#include <LibTest/TestCase.h>
#include <LibURL/Parser.h>
#include <LibURL/URL.h>
#include <LibWebCommon/UIEvents/KeyCode.h>
#include <LibWebView/Application.h>
#include <LibWebView/CanonicalTraversable.h>
#include <LibWebView/HeadlessWebView.h>
#include <LibWebView/Utilities.h>
#include <LibWebView/WebContentClient.h>
#include <LibWebView/WebContentPage.h>

namespace {

// Neither WebDriver nor the test harness drives this application, so its renderers get only what a website's would.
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
        web_content_options.expose_internals_object = WebView::ExposeInternalsObject::No;
    }

    virtual Optional<WebView::ViewImplementation&> open_blank_new_tab(Web::HTML::ActivateTab, WebView::ViewImplementation const*) const override
    {
        ++m_opened_tab_count;
        return {};
    }

    virtual void open_navigation_in_new_tab(Web::HTML::PreparedNavigationDescriptor navigation, Web::HTML::ActivateTab, WebView::ViewImplementation const*) const override
    {
        m_opened_urls.append(move(navigation.url));
    }

    size_t opened_tab_count() const { return m_opened_tab_count; }
    Vector<URL::URL> const& opened_urls() const { return m_opened_urls; }

private:
    mutable size_t m_opened_tab_count { 0 };
    mutable Vector<URL::URL> m_opened_urls;
};

// The application opens the tabs this view asks for, as it does in a browser with windows.
class TestView final : public WebView::HeadlessWebView {
public:
    explicit TestView(Core::AnonymousBuffer theme)
        : WebView::HeadlessWebView(move(theme), { 800, 600 })
    {
        initialize_tab(Web::HTML::VisibilityState::Visible);
    }

private:
    virtual ViewImplementation* create_view_for_new_tab_or_window(WebView::IsPrivate) override { return nullptr; }
};

struct Renderer {
    explicit Renderer(Core::AnonymousBuffer theme)
        : view(make<TestView>(move(theme)))
        , client(view->page().client())
        , stub(static_cast<WebContentClientStub&>(*client))
        , page_id(view->page().id())
    {
    }

    NonnullOwnPtr<TestView> view;
    NonnullRefPtr<WebView::WebContentClient> client;
    WebContentClientStub& stub;
    Web::PageId page_id;
};

}

// A renderer that a website took over sends any message it likes. What the browser does only for its user, for WebDriver
// or for a test, it does not do for the renderer's word alone.
TEST_CASE(renderer_browser_requests)
{
    Test::HeadlessTestEnvironment environment { "TestRendererBrowserRequests"sv };
    auto app = TRY_OR_FAIL(environment.create_application<TestApplication>());

    auto theme_path = LexicalPath::join(WebView::s_ladybird_resource_root, "themes"sv, "Default.ini"sv);
    auto theme = TRY_OR_FAIL(Gfx::load_system_theme(theme_path.string()));

    {
        // No page answers a dialog, which another site of the tab may have opened.
        Renderer renderer { theme };
        size_t answers = 0;
        renderer.view->on_request_accept_dialog = [&] { ++answers; };
        renderer.stub.did_request_accept_dialog(renderer.page_id);
        EXPECT_EQ(answers, 0u);
        EXPECT(!renderer.client->is_open());
    }
    {
        Renderer renderer { theme };
        size_t answers = 0;
        renderer.view->on_request_dismiss_dialog = [&] { ++answers; };
        renderer.stub.did_request_dismiss_dialog(renderer.page_id);
        EXPECT_EQ(answers, 0u);
        EXPECT(!renderer.client->is_open());
    }
    {
        Renderer renderer { theme };
        size_t answers = 0;
        renderer.view->on_request_set_prompt_text = [&](auto const&) { ++answers; };
        renderer.stub.did_request_set_prompt_text(renderer.page_id, "text"_utf16);
        EXPECT_EQ(answers, 0u);
        EXPECT(!renderer.client->is_open());
    }
    {
        Renderer renderer { theme };
        auto zoom = renderer.view->zoom_level();
        renderer.stub.did_set_browser_zoom(renderer.page_id, zoom * 2);
        EXPECT_EQ(renderer.view->zoom_level(), zoom);
        EXPECT(!renderer.client->is_open());
    }

    {
        // A tab showing a page's source opens once for each time the user asks for it.
        Renderer renderer { theme };
        renderer.stub.did_get_highlighted_source(renderer.page_id, "<p>Unasked</p>"_string);
        EXPECT_EQ(app->opened_tab_count(), 0u);
        renderer.view->page().request_source();
        renderer.stub.did_get_highlighted_source(renderer.page_id, "<p>Source</p>"_string);
        EXPECT_EQ(app->opened_tab_count(), 1u);
        renderer.stub.did_get_highlighted_source(renderer.page_id, "<p>Source</p>"_string);
        EXPECT_EQ(app->opened_tab_count(), 1u);
    }

    {
        // A page puts text where a middle click pastes from only as the user selects it.
        Renderer renderer { theme };
        app->set_clipboard_text("before"_string);
        renderer.stub.did_update_primary_selection(renderer.page_id, "unasked"_string);
        EXPECT_EQ(app->clipboard_text(), "before"_utf16);
        renderer.view->select_all();
        renderer.stub.did_update_primary_selection(renderer.page_id, "selected"_string);
        EXPECT_EQ(app->clipboard_text(), "selected"_utf16);
    }

    {
        Renderer renderer { theme };
        auto navigation_to = [&](StringView url) {
            auto navigation = renderer.view->traversable().prepare_navigation(URL::Parser::basic_parse(url).release_value());
            navigation.source_snapshot_params = Web::HTML::create_navigation_source_snapshot_without_a_source_document();
            navigation.initiator_origin_snapshot = URL::Origin::create_opaque();
            return navigation;
        };
        auto click = [&] {
            Web::MouseEvent event {};
            event.type = Web::MouseEvent::Type::MouseDown;
            event.button = Web::UIEvents::MouseButton::Primary;
            event.buttons = Web::UIEvents::MouseButton::Primary;
            renderer.view->enqueue_input_event(move(event));
        };
        auto middle_click = [&](StringView url) {
            click();
            renderer.stub.did_middle_click_link(renderer.page_id, navigation_to(url), {}, 0);
        };

        // A link opens in a new tab only what it could open in its own.
        middle_click("about:settings"sv);
        middle_click("data:text/html,<title>Fake</title>"sv);
        click();
        renderer.stub.did_click_link(renderer.page_id, navigation_to("about:settings"sv), {}, Web::UIEvents::Mod_PlatformCtrl);
        EXPECT(app->opened_urls().is_empty());

        middle_click("https://example.com/"sv);
        EXPECT_EQ(app->opened_urls().size(), 1u);
        middle_click("data:text/plain,text"sv);
        EXPECT_EQ(app->opened_urls().size(), 2u);

        // The browser does not navigate the tab itself for a page, which would skip the checks for navigations.
        auto had_navigation = renderer.view->traversable().has_uncommitted_navigation();
        renderer.stub.did_click_link(renderer.page_id, navigation_to("https://example.com/"sv), {}, 0);
        EXPECT_EQ(renderer.view->traversable().has_uncommitted_navigation(), had_navigation);
        EXPECT_EQ(app->opened_urls().size(), 2u);
        EXPECT(!renderer.client->is_open());
    }
}
