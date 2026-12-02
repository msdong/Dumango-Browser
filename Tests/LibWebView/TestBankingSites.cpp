/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/LexicalPath.h>
#include <LibCore/File.h>
#include <LibCore/StandardPaths.h>
#include <LibCore/System.h>
#include <LibFileSystem/FileSystem.h>
#include <LibTest/TestCase.h>
#include <LibURL/Parser.h>
#include <LibWebView/BankingSites.h>
#include <LibWebView/Settings.h>

static bool belongs(StringView url, ReadonlySpan<String> sites)
{
    return WebView::url_belongs_to_banking_sites(URL::Parser::basic_parse(url).release_value(), sites);
}

TEST_CASE(banking_sites_match_registrable_domains_and_origins)
{
    Array sites { "sparkasse.de"_string, "https://banking.example.com"_string };

    EXPECT(belongs("https://www.sparkasse.de/login"sv, sites));
    EXPECT(belongs("http://sparkasse.de/"sv, sites));
    EXPECT(belongs("https://banking.example.com/konto"sv, sites));

    // A look-alike, another host of the same domain, and a page that is no web page are not the bank.
    EXPECT(!belongs("https://sparkasse-login.de/"sv, sites));
    EXPECT(!belongs("https://sparkasse.de.example.org/"sv, sites));
    EXPECT(!belongs("https://www.example.com/"sv, sites));
    EXPECT(!belongs("file:///sparkasse.de"sv, sites));
}

TEST_CASE(banking_sites_parse_the_bundled_format)
{
    auto json = JsonValue::from_string(R"({"sites": ["ing.de", 3, "", "dkb.de"]})"sv).release_value();
    auto sites = WebView::parse_banking_sites(json);
    EXPECT_EQ(sites.size(), 2u);
    EXPECT_EQ(sites[0], "ing.de"sv);
    EXPECT_EQ(sites[1], "dkb.de"sv);
}

TEST_CASE(banking_site_patterns_catch_regional_banks_by_their_registrable_domain)
{
    auto json = JsonValue::from_string(R"({"patterns": ["sparkasse-*.de", "*", "*.de", "vr-*.de"]})"sv).release_value();
    auto patterns = WebView::parse_banking_site_patterns(json);
    // A pattern that would match everything, or a whole top-level domain, is left out.
    EXPECT_EQ(patterns.size(), 2u);
    auto matches = [&](StringView url) { return WebView::url_matches_banking_site_patterns(URL::Parser::basic_parse(url).release_value(), patterns); };
    EXPECT(matches("https://www.sparkasse-hannover.de/de/home.html"sv));
    EXPECT(matches("https://banking.vr-bank-ostalb.de/"sv));
    EXPECT(!matches("https://sparkasse-hannover.de.example.org/"sv));
    EXPECT(!matches("https://www.example.de/"sv));
}

// The shipped list and patterns recognize the sites of well-known German, Austrian and Swiss banks, payment services,
// crypto exchanges and the tax portal ELSTER, and
// leave ordinary sites alone.
TEST_CASE(the_shipped_list_recognizes_well_known_banks_and_payment_services)
{
    auto path = LexicalPath::join(LexicalPath(__FILE__).dirname(), "../../Base/res/ladybird/BankingSites.json"sv).string();
    auto file = MUST(Core::File::open(path, Core::File::OpenMode::Read));
    auto json = JsonValue::from_string(MUST(file->read_until_eof())).release_value();
    auto sites = WebView::parse_banking_sites(json);
    auto patterns = WebView::parse_banking_site_patterns(json);
    auto detected = [&](StringView url) {
        auto parsed = URL::Parser::basic_parse(url).release_value();
        return WebView::url_belongs_to_banking_sites(parsed, sites) || WebView::url_matches_banking_site_patterns(parsed, patterns);
    };
    for (auto url : { "https://www.paypal.com/de/home"sv, "https://www.sparkasse.de/"sv, "https://www.sparkasse-koelnbonn.de/"sv,
             "https://www.ksk-boeblingen.de/"sv, "https://www.kreissparkasse-koeln.de/"sv, "https://www.haspa.de/"sv,
             "https://www.vr.de/"sv, "https://www.volksbank-mittelhessen.de/"sv, "https://www.vrbank-sw.de/"sv,
             "https://www.berliner-volksbank.de/"sv, "https://meine.deutsche-bank.de/"sv, "https://www.commerzbank.de/"sv,
             "https://banking.ing.de/"sv, "https://banking.dkb.de/"sv, "https://www.comdirect.de/"sv, "https://app.n26.com/"sv,
             "https://www.klarna.com/de/"sv, "https://checkout.stripe.com/c/pay/x"sv, "https://www.postbank.de/"sv,
             "https://www.sparda-sw.de/"sv, "https://www.psd-nuernberg.de/"sv, "https://www.raiffeisenbank-im-allgaeuer-land.de/"sv,
             "https://www.consorsbank.de/"sv, "https://traderepublic.com/de-de"sv, "https://wise.com/de/"sv, "https://www.revolut.com/de-DE/"sv,
             "https://my.hypovereinsbank.de/"sv, "https://www.targobank.de/"sv, "https://www.santander.de/"sv, "https://www.1822direkt.de/"sv,
             "https://www.norisbank.de/"sv, "https://www.gls.de/"sv, "https://www.triodos.de/"sv, "https://www.c24.de/"sv, "https://tomorrow.one/"sv,
             "https://bunq.com/de"sv, "https://scalable.capital/"sv, "https://www.flatex.de/"sv, "https://george.sparkasse.at/"sv,
             "https://www.raiffeisen.at/"sv, "https://www.ubs.com/de"sv, "https://www.postfinance.ch/"sv, "https://www.sofort.com/"sv,
             "https://www.giropay.de/"sv, "https://www.paydirekt.de/"sv, "https://pay.google.com/"sv, "https://checkoutshopper-live.adyen.com/"sv,
             "https://www.mollie.com/"sv, "https://pay.amazon.de/"sv, "https://payments.amazon.com/"sv, "https://www.skrill.com/"sv, "https://www.paysafecard.com/"sv,
             "https://www.coinbase.com/"sv, "https://www.kraken.com/"sv, "https://www.bitpanda.com/"sv, "https://www.elster.de/eportal/"sv }) {
        if (!detected(url))
            FAIL(ByteString::formatted("{} is not recognized", url));
    }
    for (auto url : { "https://www.wikipedia.org/"sv, "https://www.spiegel.de/"sv, "https://stripe.com/de"sv, "https://www.amazon.de/"sv, "https://www.amazon.com/gp/cart"sv, "https://www.ebay.de/"sv, "https://www.otto.de/"sv, "https://www.zalando.de/"sv,
             "https://www.vrbank.example.com/"sv }) {
        if (detected(url))
            FAIL(ByteString::formatted("{} is taken for a bank", url));
    }
}

// A search engine's results are never taken for a bank, whatever the search was for, even when an earlier version saved
// the engine's domain among the user's banks. A bank's own site on the same domain, such as Google Pay, still counts.
TEST_CASE(search_engines_are_never_taken_for_a_bank)
{
    auto path = LexicalPath::join(LexicalPath(__FILE__).dirname(), "../../Base/res/ladybird/BankingSites.json"sv).string();
    auto file = MUST(Core::File::open(path, Core::File::OpenMode::Read));
    auto json = JsonValue::from_string(MUST(file->read_until_eof())).release_value();
    auto sites = WebView::parse_banking_sites(json);
    auto patterns = WebView::parse_banking_site_patterns(json);
    // NB: The domains as the banking window of earlier versions saved them.
    for (auto site : { "startpage.com"sv, "google.com"sv, "duckduckgo.com"sv, "https://www.startpage.com"sv })
        sites.append(MUST(String::from_utf8(site)));

    auto detected = [&](StringView url) {
        auto parsed = URL::Parser::basic_parse(url).release_value();
        return WebView::url_belongs_to_banking_sites(parsed, sites) || WebView::url_matches_banking_site_patterns(parsed, patterns);
    };
    for (auto url : { "https://www.startpage.com/sp/search?query=sparkasse+kraichgau+online+banking"sv,
             "https://startpage.com/search?q=paypal.com"sv, "https://www.startpage.com/do/dsearch?query=sparkasse-hannover.de"sv,
             "https://www.google.com/search?q=sparkasse-koelnbonn.de+login"sv, "https://duckduckgo.com/?q=volksbank-mittelhessen.de"sv,
             "https://www.bing.com/search?q=amazon+pay"sv, "https://search.brave.com/search?q=n26+banking"sv,
             "https://ecosia.org/search?q=deutsche+bank"sv, "https://www.ecosia.org/search?q=ing.de"sv,
             "https://search.yahoo.com/search?p=commerzbank"sv, "https://www.mojeek.com/search?q=dkb"sv,
             "https://kagi.com/search?q=comdirect"sv, "https://yandex.com/search/?text=paypal"sv }) {
        if (detected(url))
            FAIL(ByteString::formatted("{} is taken for a bank", url));
    }
    for (auto url : { "https://pay.google.com/"sv, "https://www.sparkasse-kraichgau.de/"sv, "https://www.paypal.com/"sv }) {
        if (!detected(url))
            FAIL(ByteString::formatted("{} is not recognized", url));
    }

    EXPECT(WebView::is_search_engine_site_entry("startpage.com"sv));
    EXPECT(WebView::is_search_engine_site_entry("https://www.startpage.com"sv));
    EXPECT(WebView::is_search_engine_site_entry("duckduckgo.com"sv));
    EXPECT(!WebView::is_search_engine_site_entry("sparkasse-kraichgau.de"sv));
    EXPECT(!WebView::is_search_engine_site_entry("https://pay.google.com"sv));
}

// The banking window of earlier versions saved a search engine among the user's banks once the user searched from its
// address bar. A normal window then marked every search there as a bank's page; now neither window does, and the entry
// goes while the user's real banks stay.
TEST_CASE(a_search_engine_saved_among_the_users_banks_is_no_bank)
{
    auto temp = Core::StandardPaths::tempfile_directory();
    auto pid = Core::System::getpid();
    auto banking_path = LexicalPath::join(temp, ByteString::formatted("test-banking-search-banking-{}.json", pid)).string();
    auto normal_path = LexicalPath::join(temp, ByteString::formatted("test-banking-search-normal-{}.json", pid)).string();
    {
        auto file = MUST(Core::File::open(banking_path, Core::File::OpenMode::Write));
        MUST(file->write_until_depleted(R"({"bankingSites": ["sparkasse-kraichgau.de", "startpage.com", "https://www.google.com"]})"sv.bytes()));
    }

    auto normal = WebView::Settings::create(normal_path);
    auto url = [](StringView string) { return URL::Parser::basic_parse(string).release_value(); };
    EXPECT(!WebView::suggests_banking_window_for(url("https://www.startpage.com/sp/search?query=sparkasse+online+banking"sv), normal, banking_path));
    EXPECT(!WebView::suggests_banking_window_for(url("https://www.google.com/search?q=sparkasse-kraichgau.de"sv), normal, banking_path));
    EXPECT(WebView::suggests_banking_window_for(url("https://www.sparkasse-kraichgau.de/"sv), normal, banking_path));

    auto banking = WebView::Settings::create(banking_path);
    EXPECT_EQ(banking.banking_sites().size(), 1u);
    EXPECT_EQ(banking.banking_sites()[0], "sparkasse-kraichgau.de"sv);
    EXPECT(!banking.is_banking_url(url("https://www.startpage.com/sp/search?query=bank"sv)));
    EXPECT(banking.is_banking_url(url("https://www.sparkasse-kraichgau.de/"sv)));
    banking.add_banking_site("https://www.startpage.com"_string);
    banking.add_banking_site("duckduckgo.com"_string);
    EXPECT_EQ(banking.banking_sites().size(), 1u);

    for (auto const& path : { banking_path, normal_path }) {
        if (FileSystem::exists(path))
            MUST(FileSystem::remove(path, FileSystem::RecursionMode::Disallowed));
    }
}
