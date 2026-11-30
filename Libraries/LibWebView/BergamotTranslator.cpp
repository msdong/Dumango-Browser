/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/CharacterTypes.h>
#include <AK/Endian.h>
#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/JsonValue.h>
#include <AK/LexicalPath.h>
#include <AK/QuickSort.h>
#include <AK/RefCounted.h>
#include <AK/StringBuilder.h>
#include <LibCore/Directory.h>
#include <LibCore/EventLoop.h>
#include <LibCore/File.h>
#include <LibCore/Notifier.h>
#include <LibCore/System.h>
#include <LibCore/Timer.h>
#include <LibCrypto/Hash/Hash.h>
#include <LibFileSystem/FileSystem.h>
#include <LibHTTP/HeaderList.h>
#include <LibRequests/Request.h>
#include <LibRequests/RequestClient.h>
#include <LibURL/Parser.h>
#include <LibUnicode/CharacterTypes.h>
#include <LibWebCommon/WebView/Utilities.h>
#include <LibWebView/Application.h>
#include <LibWebView/BergamotTranslator.h>

#include <fcntl.h>

namespace WebView {

static constexpr auto catalog_url = "https://firefox.settings.services.mozilla.com/v1/buckets/main/collections/translations-models/records"sv;
static constexpr auto attachments_url = "https://firefox-settings-attachments.cdn.mozilla.net/"sv;
static constexpr u64 maximum_catalog_size = 8 * MiB;
static constexpr u64 maximum_model_file_size = 128 * MiB;
static constexpr auto english = "en"sv;

// A language as the models name it: the primary subtag of its tag, two or three lowercase letters.
static Optional<ByteString> model_language(StringView language)
{
    auto primary = primary_language_subtag(language).to_ascii_lowercase_string().to_byte_string();
    if (primary.length() < 2 || primary.length() > 3 || !all_of(primary, [](char c) { return is_ascii_lower_alpha(c); }))
        return {};
    return primary;
}

static ByteString model_name(StringView source, StringView target)
{
    return ByteString::formatted("{}-{}", source, target);
}

OwnPtr<BergamotTranslator> BergamotTranslator::create(ByteString models_directory)
{
    auto paths = get_paths_for_helper_process("TranslationServer"sv);
    if (paths.is_error())
        return {};
    for (auto const& path : paths.value()) {
        if (FileSystem::is_regular_file(path))
            return adopt_own(*new BergamotTranslator(move(models_directory), path));
    }
    return {};
}

BergamotTranslator::BergamotTranslator(ByteString models_directory, ByteString helper_path)
    : m_models_directory(move(models_directory))
    , m_helper_path(move(helper_path))
{
}

BergamotTranslator::~BergamotTranslator()
{
    for (auto const& request : m_requests)
        request->stop();
    stop_helper();
}

// The words that come up most in each language, which tell the languages written in Latin letters apart.
static constexpr Array<Array<StringView, 12>, 11> common_words { {
    { "der"sv, "die"sv, "und"sv, "das"sv, "ist"sv, "nicht"sv, "mit"sv, "den"sv, "ein"sv, "auf"sv, "sich"sv, "auch"sv },
    { "the"sv, "and"sv, "of"sv, "to"sv, "is"sv, "in"sv, "that"sv, "for"sv, "with"sv, "this"sv, "are"sv, "was"sv },
    { "le"sv, "la"sv, "les"sv, "et"sv, "des"sv, "est"sv, "une"sv, "pour"sv, "dans"sv, "pas"sv, "qui"sv, "sur"sv },
    { "el"sv, "los"sv, "las"sv, "que"sv, "del"sv, "por"sv, "una"sv, "con"sv, "para"sv, "es"sv, "como"sv, "pero"sv },
    { "il"sv, "che"sv, "di"sv, "della"sv, "per"sv, "non"sv, "una"sv, "sono"sv, "gli"sv, "del"sv, "con"sv, "anche"sv },
    { "de"sv, "het"sv, "een"sv, "van"sv, "en"sv, "niet"sv, "dat"sv, "zijn"sv, "voor"sv, "met"sv, "ook"sv, "maar"sv },
    { "o"sv, "os"sv, "que"sv, "não"sv, "uma"sv, "para"sv, "com"sv, "do"sv, "da"sv, "dos"sv, "mais"sv, "como"sv },
    { "i"sv, "nie"sv, "się"sv, "na"sv, "jest"sv, "że"sv, "do"sv, "to"sv, "jak"sv, "ale"sv, "tak"sv, "przez"sv },
    { "och"sv, "att"sv, "det"sv, "som"sv, "är"sv, "för"sv, "inte"sv, "med"sv, "den"sv, "har"sv, "till"sv, "av"sv },
    { "og"sv, "at"sv, "det"sv, "er"sv, "ikke"sv, "som"sv, "med"sv, "til"sv, "har"sv, "af"sv, "for"sv, "på"sv },
    { "a"sv, "je"sv, "se"sv, "na"sv, "že"sv, "to"sv, "není"sv, "jsou"sv, "pro"sv, "jako"sv, "ale"sv, "také"sv },
} };
static constexpr Array common_word_languages { "de"sv, "en"sv, "fr"sv, "es"sv, "it"sv, "nl"sv, "pt"sv, "pl"sv, "sv"sv, "da"sv, "cs"sv };

Optional<String> BergamotTranslator::guess_language(Utf16View const& text)
{
    // A script that only one language is written in tells that language.
    HashMap<String, size_t> script_languages;
    size_t letters = 0;
    for (auto code_point : text) {
        if (!Unicode::code_point_has_letter_general_category(code_point))
            continue;
        ++letters;
        if (code_point < 0x250)
            continue;
        if (auto language = Unicode::likely_language_for_script_of(code_point); language.has_value())
            script_languages.ensure(*language)++;
    }
    for (auto const& [language, count] : script_languages) {
        if (count * 2 > letters)
            return language;
    }

    Array<size_t, common_word_languages.size()> scores {};
    size_t words = 0;
    StringBuilder word;
    auto score_word = [&] {
        if (word.is_empty())
            return;
        ++words;
        auto lowered = word.to_byte_string().to_lowercase();
        for (size_t i = 0; i < common_words.size(); ++i) {
            if (any_of(common_words[i], [&](auto common) { return common == lowered; }))
                ++scores[i];
        }
        word.clear();
    };
    for (auto code_point : text) {
        if (Unicode::code_point_has_letter_general_category(code_point))
            word.append_code_point(code_point);
        else
            score_word();
        if (words > 2000)
            break;
    }
    score_word();

    size_t best = 0;
    for (size_t i = 1; i < scores.size(); ++i) {
        if (scores[i] > scores[best])
            best = i;
    }
    // NB: A text says its language when enough of its words are common in it, and clearly more than in the next one.
    size_t second = 0;
    for (size_t i = 0; i < scores.size(); ++i) {
        if (i != best)
            second = max(second, scores[i]);
    }
    if (words < 8 || scores[best] * 10 < words || scores[best] < second * 3 / 2 + 2)
        return {};
    return MUST(String::from_utf8(common_word_languages[best]));
}

void BergamotTranslator::detect_language(Web::TranslationLanguageSample const& sample, Function<void(Optional<String>)> on_complete)
{
    if (sample.declared_language.has_value()) {
        if (auto language = model_language(*sample.declared_language); language.has_value()) {
            on_complete(MUST(String::from_byte_string(*language)));
            return;
        }
    }
    on_complete(guess_language(sample.text.utf16_view()));
}

namespace {

struct FetchState : RefCounted<FetchState> {
    AK_ALLOC_WITH_KMALLOC;

    ByteBuffer body;
    bool ok { false };
    Function<void(Optional<ByteBuffer>)> on_complete;
};

}

void BergamotTranslator::fetch(ByteString const& url_string, u64 maximum_size, Function<void(Optional<ByteBuffer>)> on_complete)
{
    auto url = URL::Parser::basic_parse(url_string);
    auto client = Application::request_server_client();
    if (!url.has_value() || client.is_error()) {
        on_complete({});
        return;
    }
    auto headers = HTTP::HeaderList::create();
    // NB: The browser says honestly what fetches the models, as Mozilla's attachment server refuses the user agent that
    //     pages see with 406 Not Acceptable.
    headers->set({ "User-Agent"sv, "Dumango Browser"sv });
    headers->set({ "Accept"sv, "*/*"sv });
    auto request = client.value()->start_request("GET"sv, *url, {}, *headers, {}, HTTP::CacheMode::NoStore, HTTP::Cookie::IncludeCredentials::No);
    if (!request) {
        on_complete({});
        return;
    }
    m_requests.set(*request);

    auto shared = adopt_ref(*new FetchState);
    shared->on_complete = move(on_complete);
    auto finish = [this, request = NonnullRefPtr { *request }, shared](bool succeeded) {
        if (!shared->on_complete)
            return;
        auto callback = move(shared->on_complete);
        shared->on_complete = nullptr;
        m_requests.remove(request);
        if (succeeded && shared->ok)
            callback(move(shared->body));
        else
            callback({});
    };
    auto timeout = Core::Timer::create_single_shot(AK::Duration::from_seconds(180), [request = NonnullRefPtr { *request }] { request->stop(); });
    timeout->start();
    request->set_stop_callback([finish, timeout] { timeout->stop(); finish(false); });
    auto receive = [shared, maximum_size](ReadonlyBytes data) {
        if (shared->body.size() + data.size() > maximum_size || shared->body.try_append(data).is_error())
            shared->ok = false;
    };
    request->set_unbuffered_request_callbacks(
        [shared](NonnullRefPtr<HTTP::HeaderList>, Optional<u32> response_code, Optional<String> const&, Requests::CacheState) {
            shared->ok = response_code == 200u;
        },
        [receive](Requests::ResponseData data) { receive(data.bytes()); },
        [receive](Core::ImmutableBytes data) { receive(data.bytes()); },
        [finish, timeout, shared](u64, Requests::RequestTimingInfo const&, Optional<Requests::NetworkError> network_error) {
            timeout->stop();
            finish(!network_error.has_value());
        });
}

void BergamotTranslator::with_catalog(Function<void(bool)> on_ready)
{
    if (m_catalog.has_value()) {
        on_ready(true);
        return;
    }
    // NB: A catalog that could not be had is not asked for again for a while, which would slow every page down.
    if (m_catalog_failed_at.has_value() && UnixDateTime::now() - *m_catalog_failed_at < AK::Duration::from_seconds(300)) {
        on_ready(false);
        return;
    }
    m_catalog_waiters.append(move(on_ready));
    if (m_catalog_requested)
        return;
    m_catalog_requested = true;

    // The catalog from the last time serves at once, while a fresh one is fetched for the next start.
    auto cached_path = LexicalPath::join(m_models_directory, "catalog.json"sv).string();
    if (auto file = Core::File::open(cached_path, Core::File::OpenMode::Read); !file.is_error()) {
        if (auto contents = file.value()->read_until_eof(); !contents.is_error()) {
            did_fetch_catalog(contents.release_value());
            if (m_catalog.has_value())
                return;
        }
    }
    fetch(catalog_url, maximum_catalog_size, [this, cached_path](Optional<ByteBuffer> body) {
        if (body.has_value()) {
            if (auto created = Core::Directory::create(LexicalPath { m_models_directory }, Core::Directory::CreateDirectories::Yes, 0700); !created.is_error()) {
                if (auto file = Core::File::open(cached_path, Core::File::OpenMode::Write | Core::File::OpenMode::Truncate, 0600); !file.is_error())
                    (void)file.value()->write_until_depleted(body->bytes());
            }
        }
        did_fetch_catalog(move(body));
    });
}

// Whether a version such as "2.1" is newer than another, part by part.
static bool is_newer_version(StringView version, StringView than)
{
    auto parts = version.split_view('.');
    auto other_parts = than.split_view('.');
    for (size_t i = 0; i < max(parts.size(), other_parts.size()); ++i) {
        auto part = i < parts.size() ? parts[i].to_number<u32>().value_or(0) : 0;
        auto other = i < other_parts.size() ? other_parts[i].to_number<u32>().value_or(0) : 0;
        if (part != other)
            return part > other;
    }
    return false;
}

void BergamotTranslator::did_fetch_catalog(Optional<ByteBuffer> body)
{
    m_catalog_requested = false;
    Optional<HashMap<ByteString, Vector<ModelFile>>> catalog;
    if (body.has_value()) {
        auto json = JsonValue::from_string(StringView { body->bytes() });
        if (!json.is_error() && json.value().is_object()) {
            if (auto records = json.value().as_object().get_array("data"sv); records.has_value()) {
                // The newest version of each file of each pair, of the records every release gets.
                HashMap<ByteString, ByteString> versions;
                HashMap<ByteString, Vector<ModelFile>> files;
                records->for_each([&](JsonValue const& entry) {
                    if (!entry.is_object())
                        return;
                    auto const& record = entry.as_object();
                    auto from = record.get_string("fromLang"sv);
                    auto to = record.get_string("toLang"sv);
                    auto file_type = record.get_string("fileType"sv);
                    auto version = record.get_string("version"sv);
                    auto attachment = record.get_object("attachment"sv);
                    if (!from.has_value() || !to.has_value() || !file_type.has_value() || !version.has_value() || !attachment.has_value())
                        return;
                    if (!record.get_string("filter_expression"sv).value_or({}).is_empty())
                        return;
                    auto source = model_language(*from);
                    auto target = model_language(*to);
                    if (!source.has_value() || !target.has_value() || (*source != english && *target != english))
                        return;
                    if (!file_type->is_one_of("model"sv, "lex"sv, "vocab"sv, "srcvocab"sv, "trgvocab"sv))
                        return;
                    auto location = attachment->get_string("location"sv);
                    auto hash = attachment->get_string("hash"sv);
                    auto size = attachment->get_u64("size"sv);
                    if (!location.has_value() || !hash.has_value() || !size.has_value() || location->contains(".."sv))
                        return;
                    auto name = model_name(*source, *target);
                    auto key = ByteString::formatted("{}/{}", name, *file_type);
                    auto existing = versions.get(key);
                    if (existing.has_value() && !is_newer_version(*version, *existing))
                        return;
                    versions.set(key, version->to_byte_string());
                    auto& pair_files = files.ensure(name);
                    pair_files.remove_all_matching([&](auto const& file) { return file.file_type == file_type->bytes_as_string_view(); });
                    pair_files.append({ file_type->to_byte_string(), location->to_byte_string(), *size, hash->to_byte_string() });
                });
                // NB: Only a pair with a model, a shortlist and its vocabulary can translate.
                HashMap<ByteString, Vector<ModelFile>> complete;
                for (auto& [name, pair_files] : files) {
                    auto has = [&](StringView type) { return any_of(pair_files, [&](auto const& file) { return file.file_type == type; }); };
                    if (has("model"sv) && has("lex"sv) && (has("vocab"sv) || (has("srcvocab"sv) && has("trgvocab"sv))))
                        complete.set(name, move(pair_files));
                }
                if (!complete.is_empty())
                    catalog = move(complete);
            }
        }
    }
    if (catalog.has_value())
        m_catalog = move(catalog);
    else
        m_catalog_failed_at = UnixDateTime::now();

    auto waiters = move(m_catalog_waiters);
    for (auto& waiter : waiters)
        waiter(m_catalog.has_value());
}

Vector<ByteString> BergamotTranslator::models_for(StringView source_language, StringView target_language) const
{
    auto source = model_language(source_language);
    auto target = model_language(target_language);
    if (!m_catalog.has_value() || !source.has_value() || !target.has_value() || *source == *target)
        return {};
    if (auto direct = model_name(*source, *target); m_catalog->contains(direct))
        return { direct };
    auto first = model_name(*source, english);
    auto second = model_name(english, *target);
    if (m_catalog->contains(first) && m_catalog->contains(second))
        return { first, second };
    return {};
}

bool BergamotTranslator::is_installed(ByteString const& model) const
{
    auto directory = LexicalPath::join(m_models_directory, model).string();
    auto has = [&](StringView file) { return FileSystem::is_regular_file(LexicalPath::join(directory, file).string()); };
    return has("model.bin"sv) && has("lex.bin"sv) && (has("vocab.spm"sv) || (has("srcvocab.spm"sv) && has("trgvocab.spm"sv)));
}

void BergamotTranslator::target_languages(String const& source_language, Vector<String> const& candidates, Function<void(Vector<TargetLanguage>)> on_complete)
{
    with_catalog([this, source_language, candidates, on_complete = move(on_complete)](bool) mutable {
        Vector<TargetLanguage> targets;
        for (auto const& candidate : candidates) {
            auto models = models_for(source_language, candidate);
            if (models.is_empty())
                continue;
            TargetLanguage target { .language = candidate };
            for (auto const& model : models) {
                if (is_installed(model))
                    continue;
                target.needs_download = true;
                if (m_downloading.contains(model))
                    target.downloading = true;
            }
            if (target.needs_download) {
                auto add = [&](StringView language) {
                    auto name = MUST(String::from_utf8(language));
                    if (language != english && !target.languages_to_download.contains_slow(name))
                        target.languages_to_download.append(name);
                };
                for (auto const& model : models) {
                    if (is_installed(model))
                        continue;
                    auto parts = model.split_view('-');
                    add(parts[0]);
                    add(parts[1]);
                }
            }
            targets.append(move(target));
        }
        on_complete(move(targets));
    });
}

void BergamotTranslator::open_language_download_settings()
{
}

void BergamotTranslator::download_languages(String const& source_language, String const& target_language)
{
    with_catalog([this, source_language, target_language](bool ready) {
        if (!ready)
            return;
        for (auto const& model : models_for(source_language, target_language)) {
            if (is_installed(model) || m_downloading.contains(model))
                continue;
            m_downloading.set(model);
            m_download_queue.enqueue(model);
        }
        if (on_languages_changed)
            on_languages_changed();
        download_next();
    });
}

void BergamotTranslator::download_next()
{
    while (!m_download_queue.is_empty()) {
        auto model = m_download_queue.dequeue();
        auto files = m_catalog->get(model);
        if (!files.has_value()) {
            m_downloading.remove(model);
            continue;
        }
        download_file(model, *files, 0);
        return;
    }
}

// The files of a pair go into a directory of their own, which takes the pair's name once all of them are there and
// match their SHA-256, so the helper never sees half a pair.
void BergamotTranslator::download_file(ByteString const& model, Vector<ModelFile> files, size_t index)
{
    auto partial_directory = LexicalPath::join(m_models_directory, ByteString::formatted("{}.partial", model)).string();
    auto finish = [this, model](bool succeeded) {
        if (!succeeded)
            warnln("Unable to download the translation model {}", model);
        m_downloading.remove(model);
        if (on_languages_changed)
            on_languages_changed();
        download_next();
    };

    if (index == files.size()) {
        auto directory = LexicalPath::join(m_models_directory, model).string();
        (void)FileSystem::remove(directory, FileSystem::RecursionMode::Allowed);
        finish(!Core::System::rename(partial_directory, directory).is_error());
        return;
    }
    if (index == 0) {
        (void)FileSystem::remove(partial_directory, FileSystem::RecursionMode::Allowed);
        if (Core::Directory::create(LexicalPath { partial_directory }, Core::Directory::CreateDirectories::Yes, 0700).is_error()) {
            finish(false);
            return;
        }
    }

    auto const& file = files[index];
    if (file.size > maximum_model_file_size) {
        finish(false);
        return;
    }
    auto url = ByteString::formatted("{}{}", attachments_url, file.location);
    fetch(url, maximum_model_file_size, [this, model, files, index, partial_directory, finish](Optional<ByteBuffer> body) mutable {
        auto const& file = files[index];
        if (!body.has_value() || body->size() != file.size) {
            warnln("The translation model file {} did not arrive whole ({} of {} bytes)", file.location, body.has_value() ? body->size() : 0, file.size);
            finish(false);
            return;
        }
        auto digest = Crypto::Hash::digest(Crypto::Hash::HashKind::SHA256, body->bytes());
        StringBuilder hex;
        for (auto byte : digest.bytes())
            hex.appendff("{:02x}", byte);
        if (hex.to_byte_string() != file.sha256.to_lowercase()) {
            warnln("The translation model file {} does not match its SHA-256", file.location);
            finish(false);
            return;
        }
        auto name = file.file_type == "model"sv ? "model.bin"sv : file.file_type == "lex"sv ? "lex.bin"sv : file.file_type == "vocab"sv ? "vocab.spm"sv : file.file_type == "srcvocab"sv ? "srcvocab.spm"sv : "trgvocab.spm"sv;
        auto path = LexicalPath::join(partial_directory, name).string();
        auto written = [&]() -> ErrorOr<void> {
            auto output = TRY(Core::File::open(path, Core::File::OpenMode::Write | Core::File::OpenMode::Truncate, 0600));
            TRY(output->write_until_depleted(body->bytes()));
            return {};
        }();
        if (written.is_error()) {
            finish(false);
            return;
        }
        download_file(model, move(files), index + 1);
    });
}

Translator::SessionId BergamotTranslator::create_session(String const& source_language, String const& target_language, bool)
{
    auto id = m_next_session_id++;
    m_sessions.set(id, Session { models_for(source_language, target_language), false });
    return id;
}

void BergamotTranslator::close_session(SessionId id)
{
    m_sessions.remove(id);
}

ErrorOr<void> BergamotTranslator::start_helper()
{
    if (m_helper.has_value())
        return {};
    TRY(Core::Directory::create(LexicalPath { m_models_directory }, Core::Directory::CreateDirectories::Yes, 0700));
    auto input = TRY(Core::System::pipe2(O_CLOEXEC));
    auto output = TRY(Core::System::pipe2(O_CLOEXEC));
    // NB: The process gets the path it runs from as its first argument by itself.
    Vector<ByteString> arguments { m_models_directory };
    Core::ProcessSpawnOptions options {
        .name = "TranslationServer"sv,
        .executable = m_helper_path,
        .die_with_parent = true,
        .arguments = arguments,
        .file_actions = { Core::FileAction::DupFd { input[0], STDIN_FILENO }, Core::FileAction::DupFd { output[1], STDOUT_FILENO } },
    };
    auto process = Core::Process::spawn(options);
    (void)Core::System::close(input[0]);
    (void)Core::System::close(output[1]);
    if (process.is_error()) {
        (void)Core::System::close(input[1]);
        (void)Core::System::close(output[0]);
        return process.release_error();
    }
    m_helper = process.release_value();
    m_helper_input = input[1];
    m_helper_output = output[0];
    m_helper_notifier = Core::Notifier::construct(m_helper_output, Core::Notifier::Type::Read);
    m_helper_notifier->on_activation = [this] { read_from_helper(); };
    return {};
}

void BergamotTranslator::stop_helper()
{
    if (m_helper_notifier) {
        m_helper_notifier->set_enabled(false);
        m_helper_notifier = nullptr;
    }
    if (m_helper_input >= 0)
        (void)Core::System::close(exchange(m_helper_input, -1));
    if (m_helper_output >= 0)
        (void)Core::System::close(exchange(m_helper_output, -1));
    if (m_helper.has_value()) {
        (void)m_helper->wait_for_termination();
        m_helper.clear();
    }
    m_helper_buffer.clear();
}

void BergamotTranslator::fail_pending_requests()
{
    auto pending = move(m_pending_requests);
    for (auto& [id, callback] : pending)
        callback({});
}

void BergamotTranslator::read_from_helper()
{
    u8 buffer[16 * KiB];
    auto count = Core::System::read(m_helper_output, { buffer, sizeof(buffer) });
    if (count.is_error() || count.value() == 0) {
        // NB: The helper ends itself on a model it cannot read, and is started again for the next unit.
        stop_helper();
        fail_pending_requests();
        return;
    }
    m_helper_buffer.append(buffer, count.value());
    while (m_helper_buffer.size() >= 4) {
        u32 size = 0;
        memcpy(&size, m_helper_buffer.data(), 4);
        size = AK::convert_between_host_and_little_endian(size);
        if (size < 13 || size > 64 * MiB) {
            stop_helper();
            fail_pending_requests();
            return;
        }
        if (m_helper_buffer.size() < 4 + size)
            return;
        auto answer = m_helper_buffer.bytes().slice(4, size);
        u64 id = 0;
        memcpy(&id, answer.data(), 8);
        id = AK::convert_between_host_and_little_endian(id);
        bool ok = answer[8] == 1;
        u32 length = 0;
        memcpy(&length, answer.data() + 9, 4);
        length = AK::convert_between_host_and_little_endian(length);
        Optional<ByteString> html;
        if (ok && 13 + static_cast<size_t>(length) <= answer.size())
            html = ByteString { answer.slice(13, length) };
        m_helper_buffer = MUST(ByteBuffer::copy(m_helper_buffer.bytes().slice(4 + size)));
        if (auto callback = m_pending_requests.take(id); callback.has_value())
            (*callback)(move(html));
    }
}

static void append_u32(ByteBuffer& buffer, u32 value)
{
    value = AK::convert_between_host_and_little_endian(value);
    buffer.append(&value, sizeof(value));
}

void BergamotTranslator::translate(SessionId session_id, Web::TranslationUnit unit, Function<void(Optional<Vector<Web::TranslationRun>>)> on_complete)
{
    auto session = m_sessions.get(session_id);
    if (!session.has_value() || session->models.is_empty() || any_of(session->models, [&](auto const& model) { return !is_installed(model); })) {
        on_complete({});
        return;
    }
    if (auto started = start_helper(); started.is_error()) {
        on_complete({});
        return;
    }

    auto html = html_for_runs(unit.runs);
    auto id = m_next_request_id++;
    ByteBuffer request;
    u64 little_endian_id = AK::convert_between_host_and_little_endian(id);
    request.append(&little_endian_id, sizeof(little_endian_id));
    for (auto const& part : { session->models[0], session->models.size() > 1 ? session->models[1] : ByteString {}, html }) {
        append_u32(request, part.length());
        request.append(part.bytes());
    }
    ByteBuffer frame;
    append_u32(frame, request.size());
    frame.append(request.bytes());

    m_pending_requests.set(id, [this, session_id, runs = move(unit.runs), on_complete = move(on_complete)](Optional<ByteString> translated) mutable {
        // NB: A session closed in the meantime drops its units, whose callbacks never run.
        if (!m_sessions.contains(session_id))
            return;
        if (!translated.has_value()) {
            on_complete({});
            return;
        }
        on_complete(runs_from_html(*translated, runs));
    });
    if (Core::System::write(m_helper_input, frame.bytes()).is_error()) {
        stop_helper();
        fail_pending_requests();
    }
}

static void append_escaped(StringBuilder& builder, StringView text)
{
    for (auto c : text) {
        switch (c) {
        case '&':
            builder.append("&amp;"sv);
            break;
        case '<':
            builder.append("&lt;"sv);
            break;
        case '>':
            builder.append("&gt;"sv);
            break;
        case '"':
            builder.append("&quot;"sv);
            break;
        default:
            builder.append(c);
        }
    }
}

// Each run goes into an element of its own that names it, which Bergamot carries over to the words that translate it.
// A run to keep as it is goes into a <code>, which Bergamot leaves untranslated.
ByteString BergamotTranslator::html_for_runs(Vector<Web::TranslationRun> const& runs)
{
    StringBuilder builder;
    for (size_t i = 0; i < runs.size(); ++i) {
        auto tag = runs[i].keep_as_is ? "code"sv : "span"sv;
        builder.appendff("<{} data-r=\"{}\">", tag, i);
        append_escaped(builder, runs[i].text.to_utf8());
        builder.appendff("</{}>", tag);
    }
    return builder.to_byte_string();
}

static ByteString unescaped(StringView text)
{
    StringBuilder builder;
    for (size_t i = 0; i < text.length(); ++i) {
        if (text[i] != '&') {
            builder.append(text[i]);
            continue;
        }
        auto end = text.find(';', i);
        if (!end.has_value() || *end - i > 10) {
            builder.append('&');
            continue;
        }
        auto entity = text.substring_view(i + 1, *end - i - 1);
        Optional<u32> code_point;
        if (entity == "amp"sv)
            code_point = '&';
        else if (entity == "lt"sv)
            code_point = '<';
        else if (entity == "gt"sv)
            code_point = '>';
        else if (entity == "quot"sv)
            code_point = '"';
        else if (entity == "apos"sv)
            code_point = '\'';
        else if (entity == "nbsp"sv)
            code_point = 0xa0;
        else if (entity.starts_with("#x"sv) || entity.starts_with("#X"sv))
            code_point = entity.substring_view(2).to_number<u32>(TrimWhitespace::No, 16);
        else if (entity.starts_with('#'))
            code_point = entity.substring_view(1).to_number<u32>();
        if (!code_point.has_value() || *code_point > 0x10ffff) {
            builder.append('&');
            continue;
        }
        builder.append_code_point(*code_point);
        i = *end;
    }
    return builder.to_byte_string();
}

Optional<Vector<Web::TranslationRun>> BergamotTranslator::runs_from_html(StringView html, Vector<Web::TranslationRun> const& source_runs)
{
    Vector<Web::TranslationRun> runs;
    Optional<size_t> current;
    auto append_text = [&](StringView raw, Optional<size_t> index) {
        if (raw.is_empty())
            return;
        auto text = unescaped(raw);
        // NB: Text outside every element, such as the space between two, belongs with the run before it.
        auto run_index = index.has_value() ? index : (runs.is_empty() ? Optional<size_t> { 0 } : Optional<size_t> {});
        if (!run_index.has_value()) {
            auto& last = runs.last();
            last.text = Utf16String::from_utf8(MUST(String::formatted("{}{}", last.text.to_utf8(), text)));
            return;
        }
        if (*run_index >= source_runs.size())
            return;
        auto const& source = source_runs[*run_index];
        if (source.keep_as_is) {
            // NB: A run kept as it is keeps its text exactly, whatever Bergamot made of its spaces.
            if (!runs.is_empty() && runs.last().keep_as_is && runs.last().token == source.token)
                return;
            runs.append({ source.text, source.token, true });
            return;
        }
        if (!runs.is_empty() && !runs.last().keep_as_is && runs.last().token == source.token && !index.has_value())
            runs.last().text = Utf16String::from_utf8(MUST(String::formatted("{}{}", runs.last().text.to_utf8(), text)));
        else
            runs.append({ Utf16String::from_utf8(MUST(String::from_byte_string(text))), source.token, false });
    };

    size_t position = 0;
    while (position < html.length()) {
        auto tag_start = html.find('<', position);
        if (!tag_start.has_value()) {
            append_text(html.substring_view(position), current);
            break;
        }
        append_text(html.substring_view(position, *tag_start - position), current);
        auto tag_end = html.find('>', *tag_start);
        if (!tag_end.has_value())
            return {};
        auto tag = html.substring_view(*tag_start + 1, *tag_end - *tag_start - 1);
        if (tag.starts_with('/')) {
            current = {};
        } else if (auto attribute = tag.find("data-r=\""sv); attribute.has_value()) {
            auto value_start = *attribute + 8;
            auto value_end = tag.find('"', value_start);
            if (!value_end.has_value())
                return {};
            current = tag.substring_view(value_start, *value_end - value_start).to_number<size_t>();
        }
        position = *tag_end + 1;
    }
    if (runs.is_empty())
        return {};

    // NB: Bergamot moves the spaces between runs around the elements, so that two spaces end up on one side of an
    //     element and none on the other, where a word then runs into the next. Each place where two runs meet gets one
    //     space where the source has one there, and none before punctuation. A run kept as it is stays untouched.
    auto source_of = [&](Web::TranslationRun const& run) -> Optional<Web::TranslationRun const&> {
        for (auto const& source : source_runs) {
            if (source.token == run.token)
                return source;
        }
        return {};
    };
    auto text_of = [](Web::TranslationRun const& run) { return run.text.to_utf8().to_byte_string(); };
    auto set_text = [](Web::TranslationRun& run, StringView text) { run.text = Utf16String::from_utf8(MUST(String::from_utf8(text))); };
    for (size_t i = 0; i + 1 < runs.size(); ++i) {
        auto& before = runs[i];
        auto& after = runs[i + 1];
        auto before_text = text_of(before);
        auto after_text = text_of(after);
        if (!before.keep_as_is) {
            auto trimmed = before_text.view().trim_whitespace(TrimMode::Right);
            if (trimmed.length() + 1 < before_text.length())
                before_text = ByteString::formatted("{} ", trimmed);
        }
        bool space_before = !before_text.is_empty() && is_ascii_space(before_text[before_text.length() - 1]);
        bool space_after = !after_text.is_empty() && is_ascii_space(after_text[0]);
        if (space_before && space_after && !after.keep_as_is) {
            after_text = after_text.view().trim_whitespace(TrimMode::Left);
        } else if (space_before && space_after && !before.keep_as_is) {
            before_text = before_text.view().trim_whitespace(TrimMode::Right);
        } else if (!space_before && !space_after && !after_text.is_empty() && !".,;:!?)]}"sv.contains(after_text[0])) {
            auto source_before = source_of(before);
            auto source_after = source_of(after);
            auto source_before_text = source_before.has_value() ? text_of(*source_before) : ByteString {};
            auto source_after_text = source_after.has_value() ? text_of(*source_after) : ByteString {};
            bool source_has_space = (!source_before_text.is_empty() && is_ascii_space(source_before_text[source_before_text.length() - 1]))
                || (!source_after_text.is_empty() && is_ascii_space(source_after_text[0]));
            if (source_has_space && !before.keep_as_is)
                before_text = ByteString::formatted("{} ", before_text);
            else if (source_has_space && !after.keep_as_is)
                after_text = ByteString::formatted(" {}", after_text);
        }
        if (!before.keep_as_is)
            set_text(before, before_text);
        if (!after.keep_as_is)
            set_text(after, after_text);
    }
    return runs;
}

}
