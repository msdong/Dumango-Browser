/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/CharacterTypes.h>
#include <AK/HashMap.h>
#include <AK/HashTable.h>
#include <AK/Utf16View.h>
#include <LibCore/EventLoop.h>
#include <LibUnicode/CharacterTypes.h>
#include <UI/Qt/SpellCheckerEnchant.h>

#include <dlfcn.h>

namespace Ladybird {

// Enchant's C API, as libenchant-2 has it since version 2.0.
struct EnchantBroker;
struct EnchantDict;

struct EnchantFunctions {
    EnchantBroker* (*broker_init)();
    void (*broker_free)(EnchantBroker*);
    EnchantDict* (*broker_request_dict)(EnchantBroker*, char const*);
    void (*broker_free_dict)(EnchantBroker*, EnchantDict*);
    int (*dict_check)(EnchantDict*, char const*, ssize_t);
    char** (*dict_suggest)(EnchantDict*, char const*, ssize_t, size_t*);
    void (*dict_free_string_list)(EnchantDict*, char**);
    void (*dict_add)(EnchantDict*, char const*, ssize_t);
    void (*dict_add_to_session)(EnchantDict*, char const*, ssize_t);
};

static Optional<EnchantFunctions> load_enchant()
{
    void* library = dlopen("libenchant-2.so.2", RTLD_NOW | RTLD_LOCAL);
    if (!library)
        return {};
    EnchantFunctions functions {};
    auto load = [&](auto& function, char const* name) {
        function = reinterpret_cast<RemoveReference<decltype(function)>>(dlsym(library, name));
        return function != nullptr;
    };
    if (!load(functions.broker_init, "enchant_broker_init") || !load(functions.broker_free, "enchant_broker_free")
        || !load(functions.broker_request_dict, "enchant_broker_request_dict") || !load(functions.broker_free_dict, "enchant_broker_free_dict")
        || !load(functions.dict_check, "enchant_dict_check") || !load(functions.dict_suggest, "enchant_dict_suggest")
        || !load(functions.dict_free_string_list, "enchant_dict_free_string_list") || !load(functions.dict_add, "enchant_dict_add")
        || !load(functions.dict_add_to_session, "enchant_dict_add_to_session")) {
        dlclose(library);
        return {};
    }
    // NB: The library stays loaded for as long as the browser runs.
    return functions;
}

class EnchantSpellChecker final : public WebView::SpellChecker {
public:
    EnchantSpellChecker(EnchantFunctions functions, EnchantBroker* broker, Vector<EnchantDict*> dictionaries)
        : m_enchant(functions)
        , m_broker(broker)
        , m_dictionaries(move(dictionaries))
    {
    }

    virtual ~EnchantSpellChecker() override
    {
        for (auto* dictionary : m_dictionaries)
            m_enchant.broker_free_dict(m_broker, dictionary);
        m_enchant.broker_free(m_broker);
    }

    virtual DocumentTag create_document_tag() override { return m_next_tag++; }
    virtual void close_document_tag(DocumentTag tag) override { m_ignored.remove(tag); }

    virtual void check(DocumentTag tag, Utf16String const& text, Function<void(Vector<Web::SpellingError>)> on_complete) override
    {
        Vector<Web::SpellingError> errors;
        for_each_word(text.utf16_view(), [&](size_t offset, size_t length, ByteString const& word) {
            if (!is_correct(tag, word))
                errors.append({ static_cast<u32>(offset), static_cast<u32>(length) });
        });
        Core::deferred_invoke([on_complete = move(on_complete), errors = move(errors)]() mutable { on_complete(move(errors)); });
    }

    virtual void guesses(DocumentTag, Utf16String const& word, Function<void(Vector<Utf16String>)> on_complete) override
    {
        auto utf8 = word.to_utf8().to_byte_string();
        Vector<Utf16String> guesses;
        HashTable<ByteString> seen;
        for (auto* dictionary : m_dictionaries) {
            size_t count = 0;
            auto** suggestions = m_enchant.dict_suggest(dictionary, utf8.characters(), utf8.length(), &count);
            if (!suggestions)
                continue;
            for (size_t i = 0; i < count && guesses.size() < 8; ++i) {
                ByteString suggestion { suggestions[i], strlen(suggestions[i]) };
                if (seen.set(suggestion) == HashSetResult::InsertedNewEntry)
                    guesses.append(Utf16String::from_utf8(suggestion));
            }
            m_enchant.dict_free_string_list(dictionary, suggestions);
        }
        Core::deferred_invoke([on_complete = move(on_complete), guesses = move(guesses)]() mutable { on_complete(move(guesses)); });
    }

    // Ignoring holds for the tab it was asked in; learning adds the word to the user's personal dictionary.
    virtual void ignore(DocumentTag tag, Utf16String const& word) override
    {
        m_ignored.ensure(tag).set(word.to_utf8().to_byte_string());
    }

    virtual void learn(DocumentTag, Utf16String const& word) override
    {
        auto utf8 = word.to_utf8().to_byte_string();
        if (!m_dictionaries.is_empty())
            m_enchant.dict_add(m_dictionaries.first(), utf8.characters(), utf8.length());
    }

private:
    // A word is a run of letters, with apostrophes and hyphens inside it. Words with digits, and single letters, are not
    // checked, as they are names, codes and abbreviations as often as not.
    static void for_each_word(Utf16View text, Function<void(size_t offset, size_t length, ByteString const&)> callback)
    {
        size_t length = text.length_in_code_units();
        size_t index = 0;
        auto is_letter = [](u32 code_point) { return Unicode::code_point_has_letter_general_category(code_point) || Unicode::code_point_has_mark_general_category(code_point); };
        while (index < length) {
            auto code_point = text.code_point_at(index);
            if (!is_letter(code_point)) {
                index += code_point >= 0x10000 ? 2 : 1;
                continue;
            }
            size_t start = index;
            bool has_digit = false;
            size_t end = index;
            while (end < length) {
                auto current = text.code_point_at(end);
                auto width = current >= 0x10000 ? 2 : 1;
                if (is_letter(current)) {
                    end += width;
                    continue;
                }
                if (is_ascii_digit(current)) {
                    has_digit = true;
                    end += width;
                    continue;
                }
                // NB: An apostrophe or hyphen joins two parts of one word, as in "geht's" or "E-Mail".
                if ((current == '\'' || current == 0x2019 || current == '-') && end + 1 < length && is_letter(text.code_point_at(end + 1))) {
                    end += 1;
                    continue;
                }
                break;
            }
            if (!has_digit && end - start > 1)
                callback(start, end - start, MUST(text.substring_view(start, end - start).to_utf8()).to_byte_string());
            index = end;
        }
    }

    bool is_correct(DocumentTag tag, ByteString const& word)
    {
        if (auto ignored = m_ignored.get(tag); ignored.has_value() && ignored->contains(word))
            return true;
        // NB: Text may mix the languages the user reads, so a word any of their dictionaries knows is spelled right.
        for (auto* dictionary : m_dictionaries) {
            if (m_enchant.dict_check(dictionary, word.characters(), word.length()) == 0)
                return true;
        }
        return false;
    }

    EnchantFunctions m_enchant;
    EnchantBroker* m_broker { nullptr };
    Vector<EnchantDict*> m_dictionaries;
    HashMap<DocumentTag, HashTable<ByteString>> m_ignored;
    DocumentTag m_next_tag { 1 };
};

OwnPtr<WebView::SpellChecker> create_enchant_spell_checker(Vector<String> const& languages)
{
    auto enchant = load_enchant();
    if (!enchant.has_value())
        return {};
    auto* broker = enchant->broker_init();
    if (!broker)
        return {};

    Vector<EnchantDict*> dictionaries;
    HashTable<ByteString> requested;
    for (auto const& language : languages) {
        // NB: Enchant names dictionaries like de_DE, and finds de_DE for de too.
        auto tag = language.to_byte_string().replace("-"sv, "_"sv, ReplaceMode::All);
        if (requested.set(tag) != HashSetResult::InsertedNewEntry)
            continue;
        if (auto* dictionary = enchant->broker_request_dict(broker, tag.characters()))
            dictionaries.append(dictionary);
    }
    if (dictionaries.is_empty()) {
        enchant->broker_free(broker);
        return {};
    }
    return make<EnchantSpellChecker>(*enchant, broker, move(dictionaries));
}

}
