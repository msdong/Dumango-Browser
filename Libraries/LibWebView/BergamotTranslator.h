/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/ByteBuffer.h>
#include <AK/ByteString.h>
#include <AK/HashMap.h>
#include <AK/HashTable.h>
#include <AK/Queue.h>
#include <AK/RefPtr.h>
#include <AK/Time.h>
#include <LibCore/Forward.h>
#include <LibCore/Process.h>
#include <LibRequests/Forward.h>
#include <LibWebView/Translator.h>

namespace WebView {

// Translates on this device with Bergamot, the engine Firefox translates with, in a helper process that reads nothing but
// the models. The models come from Mozilla, one language pair at a time and only once the user asks for it, and are
// checked against the SHA-256 their list names. Pairs that do not include English go through English.
class WEBVIEW_API BergamotTranslator final : public Translator {
public:
    // None where there is no helper to translate with.
    static OwnPtr<BergamotTranslator> create(ByteString models_directory);
    virtual ~BergamotTranslator() override;

    virtual void detect_language(Web::TranslationLanguageSample const&, Function<void(Optional<String>)> on_complete) override;
    virtual void target_languages(String const& source_language, Vector<String> const& candidates, Function<void(Vector<TargetLanguage>)> on_complete) override;
    virtual SessionId create_session(String const& source_language, String const& target_language, bool prefer_higher_quality) override;
    virtual void choose_session_model_again(SessionId, bool) override { }
    virtual void close_session(SessionId) override;
    virtual void translate(SessionId, Web::TranslationUnit, Function<void(Optional<Vector<Web::TranslationRun>>)> on_complete) override;
    virtual void open_language_download_settings() override;
    virtual void download_languages(String const& source_language, String const& target_language) override;

    // The guess of a text's language from its words and script, for a page that does not say: a primary language tag, or
    // none if the text does not tell.
    static Optional<String> guess_language(Utf16View const&);
    // The HTML the helper translates for a unit's runs, and the runs back from the HTML it answers with.
    static ByteString html_for_runs(Vector<Web::TranslationRun> const&);
    static Optional<Vector<Web::TranslationRun>> runs_from_html(StringView html, Vector<Web::TranslationRun> const& source_runs);

private:
    struct ModelFile {
        ByteString file_type;
        ByteString location;
        u64 size { 0 };
        ByteString sha256;
    };
    struct Session {
        Vector<ByteString> models;
        bool closed { false };
    };

    BergamotTranslator(ByteString models_directory, ByteString helper_path);

    void with_catalog(Function<void(bool)>);
    void did_fetch_catalog(Optional<ByteBuffer>);
    Vector<ByteString> models_for(StringView source, StringView target) const;
    bool is_installed(ByteString const& model) const;
    void download_next();
    void download_file(ByteString const& model, Vector<ModelFile> files, size_t index);
    void fetch(ByteString const& url, u64 maximum_size, Function<void(Optional<ByteBuffer>)>);

    ErrorOr<void> start_helper();
    void stop_helper();
    void read_from_helper();
    void fail_pending_requests();

    ByteString m_models_directory;
    ByteString m_helper_path;

    Optional<HashMap<ByteString, Vector<ModelFile>>> m_catalog;
    bool m_catalog_requested { false };
    Vector<Function<void(bool)>> m_catalog_waiters;
    Optional<UnixDateTime> m_catalog_failed_at;

    Queue<ByteString> m_download_queue;
    HashTable<ByteString> m_downloading;

    HashMap<SessionId, Session> m_sessions;
    SessionId m_next_session_id { 1 };

    Optional<Core::Process> m_helper;
    int m_helper_input { -1 };
    int m_helper_output { -1 };
    RefPtr<Core::Notifier> m_helper_notifier;
    ByteBuffer m_helper_buffer;
    u64 m_next_request_id { 1 };
    HashMap<u64, Function<void(Optional<ByteString>)>> m_pending_requests;

    HashTable<NonnullRefPtr<Requests::Request>> m_requests;
};

}
