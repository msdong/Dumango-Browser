/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibGfx/ImageFormats/PNGWriter.h>
#include <LibURL/Parser.h>
#include <LibWebView/SearchEngine.h>
#include <LibWebView/Settings.h>
#include <LibWebView/URL.h>
#include <UI/Qt/Application.h>
#include <UI/Qt/ContextMenus.h>
#include <UI/Qt/HubConnection.h>
#include <UI/Qt/RemoteView.h>

namespace Ladybird {

using WebView::ContextMenuKind;
using WebView::ContextMenuMediaAction;
using WebView::ContextMenuRequest;

// NB: A shown menu can outlive its view, so its actions find the view again when the user picks them.
template<typename Callback>
static Function<void()> on_view(u64 view_id, Callback callback)
{
    return [view_id, callback = move(callback)]() mutable {
        if (auto* view = RemoteView::find(view_id))
            callback(*view);
    };
}

static void copy_text(ByteString const& text)
{
    if (!text.is_empty())
        Application::the().set_clipboard_text(MUST(String::from_byte_string(text)));
}

static NonnullRefPtr<Action> create_copy_url_action(StringView text, URL::URL const& url)
{
    return Action::create(text, ActionID::CopyURL, [url]() {
        copy_text(WebView::url_text_to_copy(url));
    });
}

// A URL from the context menu is the page's, a link's or an image's, so it's navigated to from the page, unless the
// user selected it as text.
static void add_open_in_new_tab_action(Menu& menu, u64 view_id, StringView text, URL::URL const& url, Optional<Web::HTML::PreparedNavigationDescriptor> const& navigation, bool enabled = true)
{
    auto action = Action::create(text, ActionID::OpenInNewTab, on_view(view_id, [url, navigation](RemoteView& view) {
        if (navigation.has_value())
            view.open_navigation_in_new_tab(*navigation, Web::HTML::ActivateTab::No);
        else
            view.open_url_in_new_tab(url, Web::HTML::ActivateTab::No);
    }));
    action->set_enabled(enabled);
    menu.add_action(move(action));
}

static void add_open_url_actions(Menu& menu, RemoteView& view, URL::URL const& url, Optional<Web::HTML::PreparedNavigationDescriptor> const& navigation, bool enabled = true)
{
    auto view_id = view.view_id();
    add_open_in_new_tab_action(menu, view_id, "Link in neuem Tab öffnen"sv, url, navigation, enabled);
    if (view.is_private() == WebView::IsPrivate::No) {
        auto action = Action::create("Link in neuem Fenster öffnen"sv, ActionID::OpenInNewWindow, on_view(view_id, [url, navigation](RemoteView& view) {
            if (navigation.has_value())
                view.open_navigation_in_new_window(*navigation, WebView::IsPrivate::No);
            else
                view.open_url_in_new_window(url, WebView::IsPrivate::No);
        }));
        action->set_enabled(enabled);
        menu.add_action(move(action));
    }
    if (Application::the().supports_private_browsing_windows()) {
        auto action = Action::create("Link in privatem Fenster öffnen"sv, ActionID::OpenInNewPrivateWindow, on_view(view_id, [url, navigation](RemoteView& view) {
            if (!navigation.has_value()) {
                view.open_url_in_new_window(url, WebView::IsPrivate::Yes);
                return;
            }
            // A private window still gets the page as the navigation's initiator, but never the page's URL as its
            // referrer.
            auto private_navigation = *navigation;
            private_navigation.referrer_policy = Web::ReferrerPolicy::ReferrerPolicy::NoReferrer;
            view.open_navigation_in_new_window(move(private_navigation), WebView::IsPrivate::Yes);
        }));
        action->set_enabled(enabled);
        menu.add_action(move(action));
    }
}

static void add_link_actions(Menu& menu, RemoteView& view, Web::HTML::PreparedNavigationDescriptor const& navigation, bool may_open_link)
{
    auto url = navigation.url;
    auto copy_url_text = [&] {
        switch (WebView::url_type(url)) {
        case WebView::URLType::Email:
            return "E-Mail-Adresse kopieren"sv;
        case WebView::URLType::Telephone:
            return "Telefonnummer kopieren"sv;
        case WebView::URLType::Other:
            return "Link kopieren"sv;
        }
        VERIFY_NOT_REACHED();
    }();

    add_open_url_actions(menu, view, url, navigation, may_open_link);
    menu.add_separator();
    menu.add_action(create_copy_url_action(copy_url_text, url));
    menu.add_action(Action::create("Verknüpfte Datei herunterladen"sv, ActionID::DownloadLinkedFile, on_view(view.view_id(), [url](RemoteView& view) {
        view.download_url(url, RemoteView::PromptForPath::No);
    })));
    menu.add_action(Action::create("Link speichern unter…"sv, ActionID::DownloadLinkedFileAs, on_view(view.view_id(), [url](RemoteView& view) {
        view.download_url(url, RemoteView::PromptForPath::Yes);
    })));
}

// Text can be edited only in a field, and copied only where there is some.
static void add_text_edit_actions(Menu& menu, u64 view_id, bool is_editable, bool has_selected_text)
{
    if (is_editable) {
        menu.add_action(Action::create("Ausschneiden"sv, ActionID::CutSelection, on_view(view_id, [](RemoteView& view) {
            HubConnection::the().async_view_cut_selection(view.view_id());
        })));
    }
    if (is_editable || has_selected_text) {
        menu.add_action(Action::create("Kopieren"sv, ActionID::CopySelection, on_view(view_id, [](RemoteView& view) {
            view.selected_text()->when_resolved(copy_text);
        })));
    }
    if (is_editable) {
        menu.add_action(Action::create("Einfügen"sv, ActionID::Paste, on_view(view_id, [](RemoteView& view) {
            HubConnection::the().async_view_paste(view.view_id(), Web::Clipboard::PasteMode::AllMimeTypes);
        })));
        menu.add_action(Action::create("Einfügen und Stil anpassen"sv, ActionID::PasteAndMatchStyle, on_view(view_id, [](RemoteView& view) {
            HubConnection::the().async_view_paste(view.view_id(), Web::Clipboard::PasteMode::PlainTextOnly);
        })));
        menu.add_action(Action::create("Alles auswählen"sv, ActionID::SelectAll, on_view(view_id, [](RemoteView& view) {
            HubConnection::the().async_view_select_all(view.view_id());
        })));
    }
}

static void add_look_up_action(Menu& menu, u64 view_id, ContextMenuRequest const& request)
{
    if (!request.dictionary_lookup.has_value())
        return;

    menu.add_action(Action::create("Nachschlagen"sv, ActionID::LookUpSelectedText, on_view(view_id, [lookup = *request.dictionary_lookup, position = request.dictionary_lookup_position](RemoteView& view) {
        if (view.on_request_dictionary_lookup)
            view.on_request_dictionary_lookup(lookup, position);
    })));
}

static void add_search_action(Menu& menu, u64 view_id, Optional<String> const& selected_text)
{
    auto const& search_engine = Application::settings().search_engine_settings().engine;
    if (!search_engine.has_value() || !selected_text.has_value())
        return;

    auto url = URL::Parser::basic_parse(search_engine->format_search_query_for_navigation(*selected_text));
    VERIFY(url.has_value());

    menu.add_action(Action::create(search_engine->format_search_query_for_display(*selected_text), ActionID::SearchSelectedText, on_view(view_id, [url = url.release_value()](RemoteView& view) {
        view.open_url_in_new_tab(url, Web::HTML::ActivateTab::Yes);
    })));
}

static void add_spelling_actions(Menu& menu, u64 view_id, ContextMenuRequest const& request)
{
    if (!request.misspelled_word.has_value())
        return;

    for (auto const& guess : request.spelling_guesses) {
        menu.add_action(Action::create(MUST(guess.utf16_view().to_utf8()), ActionID::SpellingGuess, [view_id, guess]() {
            HubConnection::the().async_view_replace_context_menu_misspelling(view_id, guess);
        }));
    }
    if (request.spelling_guesses.is_empty()) {
        auto no_guesses_action = Action::create("Keine Vorschläge gefunden"sv, ActionID::NoSpellingGuesses, [] { });
        no_guesses_action->set_enabled(false);
        menu.add_action(move(no_guesses_action));
    }
    menu.add_separator();
    menu.add_action(Action::create("Rechtschreibung ignorieren"sv, ActionID::IgnoreSpelling, [view_id, word = *request.misspelled_word]() {
        HubConnection::the().async_view_ignore_misspelling(view_id, word);
    }));
    menu.add_action(Action::create("Rechtschreibung lernen"sv, ActionID::LearnSpelling, [view_id, word = *request.misspelled_word]() {
        HubConnection::the().async_view_learn_misspelling(view_id, word);
    }));
}

static void add_copy_link_to_highlight_action(Menu& menu, RemoteView& view, ContextMenuRequest const& request)
{
    if (request.makes_link_to_highlight)
        menu.add_action(view.copy_link_to_highlight_action());
}

// The element is the one under the cursor when the context menu opened, so a page that changes while the menu is open
// still has the element the user clicked on.
static void add_inspect_element_action(Menu& menu, u64 view_id, ContextMenuRequest const& request)
{
    if (!request.can_inspect_element)
        return;
    menu.add_separator();
    menu.add_action(Action::create("Element untersuchen"sv, ActionID::InspectElement, [view_id]() {
        HubConnection::the().async_view_inspect_context_menu_element(view_id);
    }));
}

// Hides the element under the cursor, or one around it, with a cosmetic rule the user can edit in the settings. What the
// user hid on the site can be shown again from here as well, as with the element pickers of other blockers.
static void add_block_element_action(Menu& menu, RemoteView& view)
{
    if (!Application::settings().content_blocker_enabled() || !view.url().scheme().is_one_of("http"sv, "https"sv))
        return;
    menu.add_separator();
    menu.add_action(Action::create("Element blockieren…"sv, ActionID::BlockElement, [view_id = view.view_id()]() {
        HubConnection::the().async_view_block_context_menu_element(view_id);
    }));

    auto host = MUST(String::from_utf8(view.url().serialized_host()));
    auto rules = Application::settings().element_hiding_rules_for_host(host);
    if (rules.is_empty())
        return;
    // NB: The rules that let a page scroll again go along with a hidden layer, but are no element of their own.
    size_t elements = 0;
    for (auto const& rule : rules) {
        if (!WebView::Settings::is_scroll_unlock_rule(rule))
            ++elements;
    }
    auto title = elements <= 1 ? "Ausgeblendetes Element wieder anzeigen"_string : MUST(String::formatted("{} ausgeblendete Elemente wieder anzeigen", elements));
    menu.add_action(Action::create(title, ActionID::ShowHiddenElements, [view_id = view.view_id(), rules = move(rules)]() {
        if (Application::settings().remove_custom_content_blocker_filters(rules).is_error())
            return;
        if (auto* view = RemoteView::find(view_id); view && view->on_element_hiding_rules_changed)
            view->on_element_hiding_rules_changed(rules, false);
    }));
}

static NonnullRefPtr<Menu> create_page_context_menu(RemoteView& view, ContextMenuRequest const& request)
{
    auto view_id = view.view_id();

    // The page's own items are left out where the menu is about the text.
    auto is_about_page = !request.is_editable && !request.selected_text.has_value();

    auto menu = Menu::create("Seiten-Kontextmenü"sv);
    add_spelling_actions(*menu, view_id, request);
    menu->add_separator();
    add_look_up_action(*menu, view_id, request);
    if (is_about_page) {
        menu->add_action(view.navigate_back_action());
        menu->add_action(view.navigate_forward_action());
        menu->add_action(Action::create("Neu laden"sv, ActionID::Reload, on_view(view_id, [](RemoteView& view) { view.reload(); })));
    }
    menu->add_separator();
    add_text_edit_actions(*menu, view_id, request.is_editable, request.selected_text.has_value());
    menu->add_separator();
    add_search_action(*menu, view_id, request.selected_text);
    add_copy_link_to_highlight_action(*menu, view, request);
    menu->add_separator();
    if (view.reader_view_available() || view.is_showing_reader_view()) {
        menu->add_action(Action::create(view.is_showing_reader_view() ? "Leseansicht beenden"sv : "Leseansicht"sv, ActionID::ReaderView, on_view(view_id, [](RemoteView& view) {
            view.toggle_reader_view();
        })));
    }
    if (is_about_page) {
        auto view_source_action = Action::create("Seitenquelltext anzeigen"sv, ActionID::ViewSource, [view_id] {
            HubConnection::the().async_view_get_source(view_id);
        });
        view_source_action->set_enabled(view.can_view_source());
        menu->add_action(move(view_source_action));
    }
    auto report_website_issue_action = Action::create("Seite funktioniert nicht…"sv, ActionID::ReportWebsiteIssue, on_view(view_id, [](RemoteView& view) {
        view.report_website_issue();
    }));
    report_website_issue_action->set_enabled(view.can_report_website_issue());
    menu->add_action(move(report_website_issue_action));
    menu->add_separator();
    if (is_about_page) {
        menu->add_action(Action::create("Screenshot aufnehmen…"sv, ActionID::TakeScreenshot, on_view(view_id, [](RemoteView& view) {
            if (view.on_request_screenshot)
                view.on_request_screenshot();
        })));
        if (view.url().scheme().is_one_of("http"sv, "https"sv)) {
            menu->add_action(Action::create("QR-Code für diese Seite…"sv, ActionID::ShowQRCode, on_view(view_id, [](RemoteView& view) {
                if (view.on_request_qr_code)
                    view.on_request_qr_code();
            })));
        }
    }
    add_block_element_action(*menu, view);
    add_inspect_element_action(*menu, view_id, request);
    return menu;
}

static NonnullRefPtr<Menu> create_selected_text_link_context_menu(RemoteView& view, ContextMenuRequest const& request, URL::URL const& url)
{
    auto view_id = view.view_id();

    auto menu = Menu::create("Kontextmenü für markierten Link"sv);
    add_look_up_action(*menu, view_id, request);
    add_open_url_actions(*menu, view, url, {});
    menu->add_separator();
    add_text_edit_actions(*menu, view_id, request.is_editable, true);
    menu->add_separator();
    add_search_action(*menu, view_id, request.selected_text);
    add_copy_link_to_highlight_action(*menu, view, request);
    add_block_element_action(*menu, view);
    add_inspect_element_action(*menu, view_id, request);
    return menu;
}

static NonnullRefPtr<Menu> create_link_context_menu(RemoteView& view, ContextMenuRequest const& request)
{
    auto menu = Menu::create("Link-Kontextmenü"sv);
    add_link_actions(*menu, view, *request.link_navigation, request.may_open_link);
    add_copy_link_to_highlight_action(*menu, view, request);
    add_block_element_action(*menu, view);
    add_inspect_element_action(*menu, view.view_id(), request);
    return menu;
}

static NonnullRefPtr<Menu> create_image_context_menu(RemoteView& view, ContextMenuRequest const& request)
{
    auto view_id = view.view_id();
    auto const& navigation = *request.navigation;
    auto url = navigation.url;

    auto copy_image_action = Action::create("Bild kopieren"sv, ActionID::CopyImage, [bitmap = request.image_bitmap]() {
        if (!bitmap.has_value() || !bitmap->is_valid())
            return;

        auto encoded = Gfx::PNGWriter::encode(*bitmap->bitmap());
        if (encoded.is_error())
            return;

        Application::the().insert_clipboard_item({ { { "image/png"_string, ByteString { encoded.value().bytes() } } } });
    });
    copy_image_action->set_enabled(request.image_bitmap.has_value());

    auto menu = Menu::create("Bild-Kontextmenü"sv);
    if (request.link_navigation.has_value()) {
        add_link_actions(*menu, view, *request.link_navigation, request.may_open_link);
        menu->add_separator();
    }
    add_open_in_new_tab_action(*menu, view_id, "Bild in neuem Tab öffnen"sv, url, navigation, request.may_open_image);
    auto open_image_action = Action::create("Bild öffnen"sv, ActionID::OpenImage, on_view(view_id, [navigation](RemoteView& view) {
        view.load(navigation);
    }));
    open_image_action->set_enabled(request.may_open_image);
    menu->add_action(move(open_image_action));
    menu->add_separator();
    menu->add_action(move(copy_image_action));
    menu->add_action(create_copy_url_action("Bildadresse kopieren"sv, url));
    menu->add_action(Action::create("Bild speichern unter…"sv, ActionID::SaveImage, on_view(view_id, [url, image_mime_type = request.image_mime_type](RemoteView& view) {
        view.download_url(url, RemoteView::PromptForPath::Yes, image_mime_type);
    })));
    add_block_element_action(*menu, view);
    add_inspect_element_action(*menu, view_id, request);
    return menu;
}

static NonnullRefPtr<Menu> create_media_context_menu(RemoteView& view, ContextMenuRequest const& request)
{
    auto view_id = view.view_id();
    auto const& media = *request.media;

    auto send = [view_id](ContextMenuMediaAction action) {
        return [view_id, action]() {
            HubConnection::the().async_view_do_context_menu_media_action(view_id, action);
        };
    };

    auto menu = Menu::create("Medien-Kontextmenü"sv);
    if (media.is_playing)
        menu->add_action(Action::create("Pausieren"sv, ActionID::PauseMedia, send(ContextMenuMediaAction::TogglePlay)));
    else
        menu->add_action(Action::create("Abspielen"sv, ActionID::PlayMedia, send(ContextMenuMediaAction::TogglePlay)));
    if (media.is_muted)
        menu->add_action(Action::create("Ton einschalten"sv, ActionID::UnmuteMedia, send(ContextMenuMediaAction::ToggleMute)));
    else
        menu->add_action(Action::create("Ton ausschalten"sv, ActionID::MuteMedia, send(ContextMenuMediaAction::ToggleMute)));
    if (media.has_user_agent_controls)
        menu->add_action(Action::create("Steuerelemente ausblenden"sv, ActionID::HideControls, send(ContextMenuMediaAction::ToggleControls)));
    else
        menu->add_action(Action::create("Steuerelemente anzeigen"sv, ActionID::ShowControls, send(ContextMenuMediaAction::ToggleControls)));
    auto loop_action = Action::create_checkable("Wiederholen"sv, ActionID::ToggleMediaLoopState, send(ContextMenuMediaAction::ToggleLoop));
    loop_action->set_checked(media.is_looping);
    menu->add_action(move(loop_action));
    menu->add_separator();
    if (media.is_picture_in_picture)
        menu->add_action(Action::create("Bild-in-Bild beenden"sv, ActionID::ExitPictureInPicture, send(ContextMenuMediaAction::TogglePictureInPicture)));
    else if (media.can_enter_picture_in_picture)
        menu->add_action(Action::create("Bild-in-Bild"sv, ActionID::EnterPictureInPicture, send(ContextMenuMediaAction::TogglePictureInPicture)));
    if (media.is_video && media.is_fullscreen)
        menu->add_action(Action::create("Vollbild beenden"sv, ActionID::ExitFullscreen, send(ContextMenuMediaAction::ToggleFullscreen)));
    else if (media.is_video)
        menu->add_action(Action::create("Vollbild"sv, ActionID::EnterFullscreen, send(ContextMenuMediaAction::ToggleFullscreen)));
    menu->add_separator();
    if (media.media_url.has_value()) {
        auto url = *media.media_url;
        // NB: The page controls the media URL, so it's opened only as a navigation from the page.
        if (request.navigation.has_value()) {
            add_open_in_new_tab_action(*menu, view_id, media.is_video ? "Video in neuem Tab öffnen"sv : "Audio in neuem Tab öffnen"sv, url, request.navigation);
            menu->add_action(Action::create(media.is_video ? "Video öffnen"sv : "Audio öffnen"sv, media.is_video ? ActionID::OpenVideo : ActionID::OpenAudio, on_view(view_id, [navigation = *request.navigation](RemoteView& view) {
                view.load(navigation);
            })));
        }
        menu->add_action(create_copy_url_action(media.is_video ? "Videoadresse kopieren"sv : "Audioadresse kopieren"sv, url));
    }
    add_block_element_action(*menu, view);
    add_inspect_element_action(*menu, view_id, request);
    return menu;
}

NonnullRefPtr<Menu> create_context_menu(RemoteView& view, ContextMenuRequest const& request)
{
    switch (request.kind) {
    case ContextMenuKind::Page:
        if (request.selected_text.has_value()) {
            if (auto url = WebView::url_from_text(*request.selected_text); url.has_value())
                return create_selected_text_link_context_menu(view, request, *url);
        }
        return create_page_context_menu(view, request);
    case ContextMenuKind::Link:
        if (request.link_navigation.has_value())
            return create_link_context_menu(view, request);
        break;
    case ContextMenuKind::Image:
        if (request.navigation.has_value())
            return create_image_context_menu(view, request);
        break;
    case ContextMenuKind::Media:
        if (request.media.has_value())
            return create_media_context_menu(view, request);
        break;
    }
    return create_page_context_menu(view, request);
}

}
