/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include "HeadlessTest.h"
#include <AK/HashTable.h>
#include <AK/LexicalPath.h>
#include <LibCore/EventLoop.h>
#include <LibCore/System.h>
#include <LibCore/TCPServer.h>
#include <LibGfx/SystemTheme.h>
#include <LibTest/TestCase.h>
#include <LibURL/Parser.h>
#include <LibWebView/Application.h>
#include <LibWebView/HeadlessWebView.h>
#include <LibWebView/ProcessManager.h>
#include <LibWebView/Utilities.h>
#include <LibWebView/WebContentClient.h>
#include <LibWebView/WebContentPage.h>
#include <signal.h>

namespace {

// Answers every connection with a small page.
class TestPageServer {
public:
    TestPageServer()
        : m_server(MUST(Core::TCPServer::try_create()))
    {
        MUST(m_server->listen(IPv4Address { 127, 0, 0, 1 }, 0));
        m_server->on_ready_to_accept = [this] {
            auto connection = MUST(m_server->accept());
            MUST(connection->write_until_depleted("HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: 20\r\nConnection: close\r\n\r\n<title>Page</title>\n"sv.bytes()));
            m_connections.append(move(connection));
        };
    }

    URL::URL url_on_host(StringView host) const
    {
        return URL::Parser::basic_parse(ByteString::formatted("http://{}:{}/", host, *m_server->local_port())).release_value();
    }

private:
    NonnullRefPtr<Core::TCPServer> m_server;
    Vector<NonnullOwnPtr<Core::TCPSocket>> m_connections;
};

class TestApplication : public Test::HeadlessApplication {
    WEB_VIEW_APPLICATION(TestApplication)

public:
    explicit TestApplication(Optional<ByteString> ladybird_binary_path)
        : Test::HeadlessApplication(move(ladybird_binary_path))
    {
    }

    bool has_spare_web_content_process() const
    {
        return WebView::Application::has_spare_web_content_process();
    }

    void change_setting_of_new_processes() { web_content_options().default_time_zone = "Asia/Tokyo"sv; }
};

Core::AnonymousBuffer load_theme()
{
    auto theme_path = LexicalPath::join(WebView::s_ladybird_resource_root, "themes"sv, "Default.ini"sv);
    return MUST(Gfx::load_system_theme(theme_path.string()));
}

pid_t wait_for_spare_web_content_process(TestApplication const& app)
{
    Core::EventLoop::current().spin_until([&] { return app.has_spare_web_content_process(); });

    Optional<pid_t> spare_pid;
    WebView::Application::process_manager().for_each_process([&](WebView::Process& process) {
        if (process.type() == WebView::ProcessType::WebContent && process.title() == "(spare)"_utf16)
            spare_pid = process.pid();
    });
    VERIFY(spare_pid.has_value());
    return *spare_pid;
}

// On macOS, a helper's end of its transport stays registered with the bootstrap server until the helper fetches it, and
// only the handling of the helper's exit releases it. So until then, the helper's death can't close the connection.
void wait_for_spare_to_fetch_its_transport([[maybe_unused]] pid_t spare_pid)
{
#if defined(AK_OS_MACH)
    // The browser records the helper's task name port once it has sent the helper its transport.
    Core::EventLoop::current().spin_until([&] {
        bool has_task_name_port = false;
        WebView::Application::process_manager().for_each_process_statistics([&](WebView::Process& process, Core::Platform::ProcessInfo const& info) {
            if (process.pid() == spare_pid && MACH_PORT_VALID(info.task_name_port.port()))
                has_task_name_port = true;
        });
        return has_task_name_port;
    });
#endif
}

bool connection_to_web_content_process_is_open(pid_t pid)
{
    bool is_open = false;
    WebView::WebContentClient::for_each_client([&](WebView::WebContentClient& client) {
        if (client.pid() != pid)
            return IterationDecision::Continue;
        is_open = client.is_open();
        return IterationDecision::Break;
    });
    return is_open;
}

}

TEST_CASE(spare_is_dropped_when_its_process_exits)
{
    Test::HeadlessTestEnvironment environment { "TestSpareWebContentProcess"sv };
    HashTable<pid_t> exited_pids;
    auto app = TRY_OR_FAIL(environment.create_application<TestApplication>());
    auto theme = load_theme();

    auto& process_manager = WebView::Application::process_manager();
    process_manager.on_process_exited = [&, handle_exit = move(process_manager.on_process_exited)](WebView::Process&& process, Optional<int> exit_status) {
        auto pid = process.pid();
        handle_exit(move(process), exit_status);
        exited_pids.set(pid);
    };

    auto first_tab = WebView::HeadlessWebView::create(theme, { 800, 600 });
    auto spare_pid = wait_for_spare_web_content_process(*app);

    MUST(Core::System::kill(spare_pid, SIGKILL));
    Core::EventLoop::current().spin_until([&] { return exited_pids.contains(spare_pid); });
    EXPECT(!app->has_spare_web_content_process());

    auto second_tab = WebView::HeadlessWebView::create(theme, { 800, 600 });
    EXPECT(second_tab->page().is_open());
    EXPECT_NE(second_tab->web_content_pid(), spare_pid);
}

TEST_CASE(spare_is_not_taken_once_its_connection_closed)
{
    Test::HeadlessTestEnvironment environment { "TestSpareWebContentProcess"sv };
    Optional<WebView::Process> held_spare_exit;
    Optional<int> held_spare_exit_status;
    auto app = TRY_OR_FAIL(environment.create_application<TestApplication>());
    auto theme = load_theme();

    auto first_tab = WebView::HeadlessWebView::create(theme, { 800, 600 });
    auto spare_pid = wait_for_spare_web_content_process(*app);
    wait_for_spare_to_fetch_its_transport(spare_pid);

    // The application handles the spare's exit only once the test lets it.
    auto& process_manager = WebView::Application::process_manager();
    auto handle_exit = move(process_manager.on_process_exited);
    process_manager.on_process_exited = [&](WebView::Process&& process, Optional<int> exit_status) {
        if (process.pid() != spare_pid) {
            handle_exit(move(process), exit_status);
            return;
        }
#if defined(AK_OS_MACOS)
        // Release any unclaimed Mach ports while the application's exit handler is delayed. Otherwise, killing
        // the spare before it fetches its transport leaves the connection open.
        WebView::Application::transport_bootstrap_server().unregister_child_transport(process.pid());
#endif
        held_spare_exit = move(process);
        held_spare_exit_status = exit_status;
    };

    MUST(Core::System::kill(spare_pid, SIGKILL));
    Core::EventLoop::current().spin_until([&] {
        return held_spare_exit.has_value() && !connection_to_web_content_process_is_open(spare_pid);
    });

    auto second_tab = WebView::HeadlessWebView::create(theme, { 800, 600 });
    EXPECT_NE(second_tab->web_content_pid(), spare_pid);

    handle_exit(held_spare_exit.release_value(), held_spare_exit_status);
    process_manager.on_process_exited = move(handle_exit);
    EXPECT(second_tab->page().is_open());
}

static void load_and_wait(WebView::HeadlessWebView& view, URL::URL const& url)
{
    bool finished = false;
    view.on_load_finish = [&](URL::URL const& finished_url) { finished |= finished_url == url; };
    view.load_from_browser_ui(url);
    Core::EventLoop::current().spin_until([&] { return finished; });
    view.on_load_finish = nullptr;
}

TEST_CASE(navigation_to_another_site_takes_the_spare)
{
    Test::HeadlessTestEnvironment environment { "TestSpareWebContentProcess"sv };
    auto app = TRY_OR_FAIL(environment.create_application<TestApplication>());
    TestPageServer server;

    auto tab = WebView::HeadlessWebView::create(load_theme(), { 800, 600 });
    load_and_wait(*tab, server.url_on_host("localhost"sv));
    auto spare_pid = wait_for_spare_web_content_process(*app);
    EXPECT_NE(tab->web_content_pid(), spare_pid);

    load_and_wait(*tab, server.url_on_host("127.0.0.1"sv));
    EXPECT_EQ(tab->web_content_pid(), spare_pid);
    EXPECT_EQ(tab->title(), "Page"_utf16);

    // The process goes on without the page it was launched with, and another one takes its place.
    auto next_spare_pid = wait_for_spare_web_content_process(*app);
    EXPECT_NE(next_spare_pid, spare_pid);
    EXPECT(connection_to_web_content_process_is_open(spare_pid));
    EXPECT(tab->page().is_open());

    // Nothing is left to keep the process once the tab goes elsewhere.
    load_and_wait(*tab, server.url_on_host("localhost"sv));
    EXPECT_NE(tab->web_content_pid(), spare_pid);
    EXPECT(tab->page().is_open());
}

TEST_CASE(spare_is_not_taken_once_a_setting_it_was_launched_with_changed)
{
    Test::HeadlessTestEnvironment environment { "TestSpareWebContentProcess"sv };
    auto app = TRY_OR_FAIL(environment.create_application<TestApplication>());
    auto theme = load_theme();

    auto first_tab = WebView::HeadlessWebView::create(theme, { 800, 600 });
    auto spare_pid = wait_for_spare_web_content_process(*app);

    app->change_setting_of_new_processes();

    auto second_tab = WebView::HeadlessWebView::create(theme, { 800, 600 });
    EXPECT_NE(second_tab->web_content_pid(), spare_pid);
    Core::EventLoop::current().spin_until([&] { return !connection_to_web_content_process_is_open(spare_pid); });
}
