/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/JsonObject.h>
#include <LibTest/TestCase.h>
#include <LibURL/Parser.h>
#include <UI/Qt/LocationEdit.h>

#include <QAction>
#include <QCoreApplication>
#include <QLabel>
#include <QToolButton>
#include <QWidget>

namespace {

class EmptySuggestionProvider final : public WebView::OmniboxSuggestionProvider {
public:
    AK_ALLOC_WITH_KMALLOC;

    virtual void query(WebView::AutocompleteQueryID query_id, String, size_t) override
    {
        on_suggestions(query_id, {}, WebView::AutocompleteResultKind::Final);
    }

    virtual void cancel() override { }
};

}

TEST_CASE(zoom_indicator_hides_while_editing_or_when_the_url_is_hidden)
{
    auto settings = WebView::Settings::create_from_json(JsonObject {});
    QWidget window;
    Ladybird::LocationEdit field(&window, settings, make<EmptySuggestionProvider>());
    window.show();
    window.activateWindow();
    QCoreApplication::processEvents();
    field.clearFocus();
    auto* zoom = new QAction("110%", &field);
    field.set_zoom_action(zoom);
    auto* zoom_button = field.findChild<QToolButton*>("LadybirdLocationZoomIndicator");
    VERIFY(zoom_button);
    EXPECT(zoom_button->isVisible());

    field.setFocus();
    EXPECT(field.hasFocus());
    EXPECT(zoom_button->isHidden());
    zoom->setText("120%");
    EXPECT(zoom_button->isHidden());

    field.clearFocus();
    EXPECT(zoom_button->isVisible());
    EXPECT(zoom_button->text() == QStringLiteral("120%"));

    field.set_url_is_hidden(true);
    EXPECT(!field.is_editing_location());
    EXPECT(zoom_button->isHidden());
    zoom->setText("130%");
    EXPECT(zoom_button->isHidden());

    field.set_url_is_hidden(false);
    EXPECT(zoom_button->isVisible());
    EXPECT(zoom_button->text() == QStringLiteral("130%"));
}

TEST_CASE(blocked_requests_badge_follows_the_count_and_hides_while_editing)
{
    auto settings = WebView::Settings::create_from_json(JsonObject {});
    QWidget window;
    Ladybird::LocationEdit field(&window, settings, make<EmptySuggestionProvider>());
    window.show();
    window.activateWindow();
    QCoreApplication::processEvents();
    field.clearFocus();
    field.set_url(URL::Parser::basic_parse("https://example.com/"sv));

    // Nothing blocked yet, so there is no badge.
    field.set_blocked_request_count(0);
    auto badge = [&] { return field.findChild<QLabel*>("LadybirdBlockedRequestsBadge"); };
    EXPECT(!badge() || badge()->isHidden());

    field.set_blocked_request_count(7);
    VERIFY(badge());
    EXPECT(badge()->isVisible());
    EXPECT(badge()->text() == QStringLiteral("7"));

    field.set_blocked_request_count(250);
    EXPECT(badge()->text() == QStringLiteral("99+"));

    // While the address is edited, the button shows something else, and the badge goes with it.
    field.setFocus();
    EXPECT(field.is_editing_location());
    EXPECT(badge()->isHidden());

    field.clearFocus();
    EXPECT(badge()->isVisible());

    // A new page starts again with nothing blocked.
    field.set_blocked_request_count(0);
    EXPECT(badge()->isHidden());
}
