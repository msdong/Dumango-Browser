/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/AtomicRefCounted.h>
#include <AK/CharacterTypes.h>
#include <AK/HashMap.h>
#include <AK/HashTable.h>
#include <AK/Utf16View.h>
#include <LibCore/EventLoop.h>
#include <LibThreading/ThreadPool.h>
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
    int (*broker_dict_exists)(EnchantBroker*, char const*);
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
        || !load(functions.broker_dict_exists, "enchant_broker_dict_exists")
        || !load(functions.dict_check, "enchant_dict_check") || !load(functions.dict_suggest, "enchant_dict_suggest")
        || !load(functions.dict_free_string_list, "enchant_dict_free_string_list") || !load(functions.dict_add, "enchant_dict_add")
        || !load(functions.dict_add_to_session, "enchant_dict_add_to_session")) {
        dlclose(library);
        return {};
    }
    // NB: The library stays loaded for as long as the browser runs.
    return functions;
}

// The broker and its dictionaries. Reading a dictionary takes long, so that happens on a thread of the pool, which
// keeps them alive while it reads even if the spellchecker goes away meanwhile.
struct EnchantBrokerHolder : public AtomicRefCounted<EnchantBrokerHolder> {
    EnchantBrokerHolder(EnchantFunctions functions, EnchantBroker* broker)
        : enchant(functions)
        , broker(broker)
    {
    }

    ~EnchantBrokerHolder()
    {
        for (auto* dictionary : dictionaries)
            enchant.broker_free_dict(broker, dictionary);
        enchant.broker_free(broker);
    }

    EnchantFunctions enchant;
    EnchantBroker* broker { nullptr };
    // Only touched by the thread that reads the dictionaries until it is done, and then only by the main thread.
    Vector<EnchantDict*> dictionaries;
};

class EnchantSpellChecker final : public WebView::SpellChecker {
public:
    EnchantSpellChecker(NonnullRefPtr<EnchantBrokerHolder> holder, Vector<ByteString> tags)
        : m_holder(move(holder))
        , m_enchant(m_holder->enchant)
        , m_alive(adopt_ref(*new AliveFlag))
    {
        // NB: Reading the dictionaries takes a good part of a second, which the browser must not wait for while it starts.
        Threading::ThreadPool::the().submit([holder = m_holder, tags = move(tags), alive = m_alive, event_loop = Core::EventLoop::current_weak()]() mutable {
            Vector<EnchantDict*> dictionaries;
            for (auto const& tag : tags) {
                if (auto* dictionary = holder->enchant.broker_request_dict(holder->broker, tag.characters()))
                    dictionaries.append(dictionary);
            }
            auto strong_event_loop = event_loop->take();
            if (!strong_event_loop) {
                holder->dictionaries = move(dictionaries);
                return;
            }
            strong_event_loop->deferred_invoke([holder = move(holder), dictionaries = move(dictionaries), alive = move(alive)]() mutable {
                holder->dictionaries = move(dictionaries);
                if (alive->checker)
                    alive->checker->dictionaries_did_load();
            });
        });
        m_alive->checker = this;
    }

    virtual ~EnchantSpellChecker() override
    {
        m_alive->checker = nullptr;
    }

    virtual DocumentTag create_document_tag() override { return m_next_tag++; }
    virtual void close_document_tag(DocumentTag tag) override { m_ignored.remove(tag); }

    virtual void check(DocumentTag tag, Utf16String const& text, Function<void(Vector<Web::SpellingError>)> on_complete) override
    {
        when_loaded([this, tag, text, on_complete = move(on_complete)]() mutable {
            Vector<Web::SpellingError> errors;
            for_each_word(text.utf16_view(), [&](size_t offset, size_t length, ByteString const& word) {
                if (!is_correct(tag, word))
                    errors.append({ static_cast<u32>(offset), static_cast<u32>(length) });
            });
            Core::deferred_invoke([on_complete = move(on_complete), errors = move(errors)]() mutable { on_complete(move(errors)); });
        });
    }

    virtual void guesses(DocumentTag, Utf16String const& word, Function<void(Vector<Utf16String>)> on_complete) override
    {
        when_loaded([this, word, on_complete = move(on_complete)]() mutable {
            auto utf8 = word.to_utf8().to_byte_string();
            Vector<Utf16String> guesses;
            HashTable<ByteString> seen;
            for (auto* dictionary : dictionaries()) {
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
        });
    }

    // Ignoring holds for the tab it was asked in; learning adds the word to the user's personal dictionary.
    virtual void ignore(DocumentTag tag, Utf16String const& word) override
    {
        m_ignored.ensure(tag).set(word.to_utf8().to_byte_string());
    }

    virtual void learn(DocumentTag, Utf16String const& word) override
    {
        when_loaded([this, word] {
            auto utf8 = word.to_utf8().to_byte_string();
            if (!dictionaries().is_empty())
                m_enchant.dict_add(dictionaries().first(), utf8.characters(), utf8.length());
        });
    }

    void dictionaries_did_load()
    {
        m_loaded = true;
        auto waiting = move(m_waiting_for_dictionaries);
        for (auto& callback : waiting)
            callback();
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
        for (auto* dictionary : dictionaries()) {
            if (m_enchant.dict_check(dictionary, word.characters(), word.length()) == 0)
                return true;
        }
        return false;
    }

    struct AliveFlag : public RefCounted<AliveFlag> {
        EnchantSpellChecker* checker { nullptr };
    };

    Vector<EnchantDict*> const& dictionaries() const { return m_holder->dictionaries; }

    // NB: Until the dictionaries are read, requests wait for them, in the order they came in.
    void when_loaded(Function<void()> callback)
    {
        if (m_loaded) {
            callback();
            return;
        }
        m_waiting_for_dictionaries.append(move(callback));
    }

    NonnullRefPtr<EnchantBrokerHolder> m_holder;
    EnchantFunctions m_enchant;
    NonnullRefPtr<AliveFlag> m_alive;
    bool m_loaded { false };
    Vector<Function<void()>> m_waiting_for_dictionaries;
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

    // NB: Whether a dictionary is there is quick to learn; reading it is not, so that waits for later.
    Vector<ByteString> tags;
    HashTable<ByteString> requested;
    for (auto const& language : languages) {
        // NB: Enchant names dictionaries like de_DE, and finds de_DE for de too.
        auto tag = language.to_byte_string().replace("-"sv, "_"sv, ReplaceMode::All);
        if (requested.set(tag) != HashSetResult::InsertedNewEntry)
            continue;
        if (enchant->broker_dict_exists(broker, tag.characters()))
            tags.append(move(tag));
    }
    if (tags.is_empty()) {
        enchant->broker_free(broker);
        return {};
    }
    return make<EnchantSpellChecker>(adopt_ref(*new EnchantBrokerHolder(*enchant, broker)), move(tags));
}

}
