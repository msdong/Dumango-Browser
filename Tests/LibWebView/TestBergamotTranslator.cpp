/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibTest/TestCase.h>
#include <LibWebView/BergamotTranslator.h>

using WebView::BergamotTranslator;

static Vector<Web::TranslationRun> example_runs()
{
    return {
        { u"The new bridge was opened on "_utf16, 7, false },
        { u"Monday"_utf16, 8, false },
        { u". Use the "_utf16, 9, false },
        { u"git push"_utf16, 10, true },
        { u" command & more."_utf16, 11, false },
    };
}

TEST_CASE(runs_become_named_elements)
{
    auto html = BergamotTranslator::html_for_runs(example_runs());
    EXPECT_EQ(html, R"(<span data-r="0">The new bridge was opened on </span><span data-r="1">Monday</span><span data-r="2">. Use the </span><code data-r="3">git push</code><span data-r="4"> command &amp; more.</span>)"sv);
}

TEST_CASE(translated_html_becomes_runs_with_their_tokens)
{
    // What Bergamot answered for the runs above, with the words of the first run on both sides of the second.
    auto html = R"(<span data-r="0">Die neue Brücke wurde am</span> <span data-r="1">Montag</span> <span data-r="0">eröffnet</span><span data-r="2">. Verwenden Sie den</span>  <code data-r="3">git  push</code><span data-r="4">Befehl &amp; mehr.</span>)"sv;
    auto runs = BergamotTranslator::runs_from_html(html, example_runs());
    EXPECT(runs.has_value());
    Vector<u32> tokens;
    for (auto const& run : *runs)
        tokens.append(run.token);
    EXPECT_EQ(tokens, (Vector<u32> { 7, 8, 7, 9, 10, 11 }));
    EXPECT_EQ((*runs)[0].text, u"Die neue Brücke wurde am "sv);
    // A run kept as it is keeps its text exactly.
    EXPECT_EQ((*runs)[4].text, u"git push"sv);
    EXPECT((*runs)[4].keep_as_is);
    // The space before the last run, which Bergamot put before the kept run, is where the source has it.
    EXPECT_EQ((*runs)[3].text, u". Verwenden Sie den "sv);
    EXPECT_EQ((*runs)[5].text, u" Befehl & mehr."sv);
}

TEST_CASE(words_of_two_runs_do_not_run_into_each_other)
{
    Vector<Web::TranslationRun> source {
        { u"The weather is nice today, and "_utf16, 1, false },
        { u"Dumango"_utf16, 2, true },
        { u" is a browser."_utf16, 3, false },
    };
    auto runs = BergamotTranslator::runs_from_html(R"(<span data-r="0">Das Wetter ist heute schön, und</span>  <code data-r="1">Dumango</code><span data-r="2">ist ein Browser.</span>)"sv, source);
    EXPECT(runs.has_value() && runs->size() == 3);
    StringBuilder text;
    for (auto const& run : *runs)
        text.append(run.text.to_utf8());
    EXPECT_EQ(text.to_byte_string(), "Das Wetter ist heute schön, und Dumango ist ein Browser."sv);
}

TEST_CASE(html_that_is_not_ours_gives_nothing)
{
    EXPECT(!BergamotTranslator::runs_from_html("<span data-r=\"0"sv, example_runs()).has_value());
    EXPECT(!BergamotTranslator::runs_from_html(""sv, example_runs()).has_value());
    // A run Bergamot names that is not there is left out.
    auto runs = BergamotTranslator::runs_from_html(R"(<span data-r="99">x</span><span data-r="1">Montag</span>)"sv, example_runs());
    EXPECT(runs.has_value() && runs->size() == 1);
}

TEST_CASE(languages_are_guessed_from_their_words_and_scripts)
{
    EXPECT_EQ(BergamotTranslator::guess_language(u"Die neue Brücke über den Fluss ist nicht nur lang, sondern auch breit, und sie wurde mit viel Geld gebaut."sv), "de"sv);
    EXPECT_EQ(BergamotTranslator::guess_language(u"The new bridge over the river is long and wide, and it was built with a lot of money for the city."sv), "en"sv);
    EXPECT_EQ(BergamotTranslator::guess_language(u"Le nouveau pont sur la rivière est long et large, et il a été construit pour les habitants de la ville."sv), "fr"sv);
    EXPECT_EQ(BergamotTranslator::guess_language(u"Новый мост через реку длинный и широкий, его построили за большие деньги."sv), "ru"sv);
    EXPECT(!BergamotTranslator::guess_language(u"OK"sv).has_value());
}
