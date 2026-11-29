/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Base64.h>
#include <AK/JsonArray.h>
#include <AK/JsonObject.h>
#include <AK/JsonValue.h>
#include <AK/LexicalPath.h>
#include <AK/ScopeGuard.h>
#include <AK/StringBuilder.h>
#include <LibCore/File.h>
#include <LibCore/Resource.h>
#include <LibCore/System.h>
#include <LibHTTP/HeaderList.h>
#include <LibRequests/Request.h>
#include <LibRequests/RequestClient.h>
#include <LibURL/Parser.h>
#include <LibWebCommon/Loader/UserAgent.h>
#include <LibWebView/Application.h>
#include <LibWebView/CertificateTransparency.h>
#include <openssl/evp.h>
#include <openssl/pem.h>

namespace WebView::CertificateTransparency {

static constexpr auto log_list_url = "https://www.gstatic.com/ct/log_list/v3/log_list.json"sv;
static constexpr auto signature_url = "https://www.gstatic.com/ct/log_list/v3/log_list.sig"sv;
static constexpr auto file_name = "CTLogList.cnf"sv;
static constexpr auto timestamp_prefix = "# log_list_timestamp: "sv;
static constexpr auto maximum_age = AK::Duration::from_seconds(70 * 24 * 60 * 60);
static constexpr auto fetch_interval = AK::Duration::from_seconds(24 * 60 * 60);
static constexpr size_t maximum_list_size = 4 * MiB;

// https://www.gstatic.com/ct/log_list/v3/log_list_pubkey.pem
static constexpr auto google_public_key = "-----BEGIN PUBLIC KEY-----\nMIICIjANBgkqhkiG9w0BAQEFAAOCAg8AMIICCgKCAgEAsu0BHGnQ++W2CTdyZyxvHHRALOZPlnu/VMVgo2m+JZ8MNbAOH2cgXb8mvOj8flsX/qPMuKIaauO+PwROMjiqfUpcFm80Kl7i97ZQyBDYKm3MkEYYpGN+skAR2OebX9G2DfDqFY8+jUpOOWtBNr3LrmVcwx+FcFdMjGDlrZ5JRmoJ/SeGKiORkbbu9eY1Wd0uVhz/xI5bQb0OgII7hEj+i/IPbJqOHgB8xQ5zWAJJ0DmG+FM6o7gk403v6W3S8qRYiR84c50KppGwe4YqSMkFbLDleGQWLoaDSpEWtESisb4JiLaY4H+Kk0EyAhPSb+49JfUozYl+lf7iFN3qRq/SIXXTh6z0S7Qa8EYDhKGCrpI03/+qprwy+my6fpWHi6aUIk4holUCmWvFxZDfixoxK0RlqbFDl2JXMBquwlQpm8u5wrsic1ksIv9z8x9zh4PJqNpCah0ciemI3YGRQqSe/mRRXBiSn9YQBUPcaeqCYan+snGADFwHuXCd9xIAdFBolw9R9HTedHGUfVXPJDiF4VusfX6BRR/qaadB+bqEArF/TzuDUr6FvOR4o8lUUxgLuZ/7HO+bHnaPFKYHHSm++z1lVDhhYuSZ8ax3T0C3FZpb7HMjZtpEorSV5ElKJEJwrhrBCMOD8L01EoSPrGlS1w22i9uGHMn/uGQKo28u7AsCAwEAAQ==\n-----END PUBLIC KEY-----\n"sv;

ByteString directory_in_profile(StringView profile_data_directory)
{
    return LexicalPath::join(profile_data_directory, "CertificateTransparency"sv).string();
}

static Optional<UnixDateTime> date_of(StringView text)
{
    auto first_line = text.substring_view(0, text.find('\n').value_or(text.length()));
    if (!first_line.starts_with(timestamp_prefix))
        return {};
    return UnixDateTime::parse("%Y-%m-%dT%H:%M:%SZ"sv, first_line.substring_view(timestamp_prefix.length()), true);
}

static Optional<LogList> read_log_list(ByteString path)
{
    auto file = Core::File::open(path, Core::File::OpenMode::Read);
    if (file.is_error())
        return {};
    auto contents = file.value()->read_until_eof();
    if (contents.is_error())
        return {};
    auto date = date_of(StringView { contents.value() });
    if (!date.has_value())
        return {};
    return LogList { move(path), *date };
}

Optional<LogList> newest_log_list(StringView profile_data_directory)
{
    Optional<LogList> newest;
    if (auto resource = Core::Resource::load_from_uri("resource://ladybird/CTLogList.cnf"sv); !resource.is_error())
        newest = read_log_list(resource.value()->filesystem_path().to_byte_string());
    if (!profile_data_directory.is_empty()) {
        if (auto fetched = read_log_list(LexicalPath::join(directory_in_profile(profile_data_directory), file_name).string()); fetched.has_value() && (!newest.has_value() || fetched->date > newest->date))
            newest = move(fetched);
    }
    return newest;
}

bool is_current(LogList const& log_list)
{
    return UnixDateTime::now() - log_list.date <= maximum_age;
}

static ErrorOr<void> verify_signature(ReadonlyBytes json, ReadonlyBytes signature)
{
    auto* bio = BIO_new_mem_buf(google_public_key.characters_without_null_termination(), static_cast<int>(google_public_key.length()));
    if (!bio)
        return Error::from_string_literal("Out of memory");
    auto* key = PEM_read_bio_PUBKEY(bio, nullptr, nullptr, nullptr);
    BIO_free(bio);
    if (!key)
        return Error::from_string_literal("The built-in key of the log list cannot be read");
    auto* context = EVP_MD_CTX_new();
    auto verified = context && EVP_DigestVerifyInit(context, nullptr, EVP_sha256(), nullptr, key) == 1
        && EVP_DigestVerify(context, signature.data(), signature.size(), json.data(), json.size()) == 1;
    EVP_MD_CTX_free(context);
    EVP_PKEY_free(key);
    if (!verified)
        return Error::from_string_literal("The signature of the log list is not Google's");
    return {};
}

ErrorOr<ByteString> verify_and_convert(ReadonlyBytes json, ReadonlyBytes signature)
{
    TRY(verify_signature(json, signature));
    auto list = TRY(JsonValue::from_string(StringView { json }));
    if (!list.is_object())
        return Error::from_string_literal("The log list is not an object");
    auto timestamp = list.as_object().get_string("log_list_timestamp"sv);
    auto operators = list.as_object().get_array("operators"sv);
    if (!timestamp.has_value() || !operators.has_value())
        return Error::from_string_literal("The log list lacks its date or operators");

    StringBuilder sections;
    Vector<ByteString> names;
    operators->for_each([&](JsonValue const& log_operator) {
        if (!log_operator.is_object())
            return;
        auto operator_name = log_operator.as_object().get_string("name"sv).value_or({});
        for (auto kind : { "logs"sv, "tiled_logs"sv }) {
            auto logs = log_operator.as_object().get_array(kind);
            if (!logs.has_value())
                continue;
            logs->for_each([&](JsonValue const& log) {
                if (!log.is_object())
                    return;
                auto key = log.as_object().get_string("key"sv);
                auto state = log.as_object().get_object("state"sv);
                // NB: A pending or rejected log never counted; a retired one counted for what it logged before.
                auto counts = state.has_value() && (state->has("usable"sv) || state->has("qualified"sv) || state->has("readonly"sv) || state->has("retired"sv));
                if (!key.has_value() || !counts || key->bytes_as_string_view().contains('\n'))
                    return;
                auto description = log.as_object().get_string("description"sv).value_or({});
                auto name = ByteString::formatted("log{}", names.size());
                sections.appendff("\n[{}]\ndescription = {}: {}\nkey = {}\n", name, operator_name.bytes_as_string_view().replace("\n"sv, " "sv, ReplaceMode::All), description.bytes_as_string_view().replace("\n"sv, " "sv, ReplaceMode::All), *key);
                names.append(move(name));
            });
        }
    });
    if (names.size() < 2)
        return Error::from_string_literal("The log list names too few logs");

    StringBuilder builder;
    builder.appendff("{}{}\nenabled_logs = {}\n", timestamp_prefix, *timestamp, ByteString::join(","sv, names));
    builder.append(sections.string_view());
    auto converted = builder.to_byte_string();
    if (!date_of(converted).has_value())
        return Error::from_string_literal("The date of the log list cannot be read");
    return converted;
}

static ErrorOr<void> store(StringView profile_data_directory, StringView contents)
{
    auto directory = directory_in_profile(profile_data_directory);
    if (auto result = Core::System::mkdir(directory, 0700); result.is_error() && result.error().code() != EEXIST)
        return result.release_error();
    auto path = LexicalPath::join(directory, file_name).string();
    auto temporary_path = ByteString::formatted("{}.new", path);
    {
        auto file = TRY(Core::File::open(temporary_path, Core::File::OpenMode::Write | Core::File::OpenMode::Truncate, 0600));
        TRY(file->write_until_depleted(contents.bytes()));
    }
    // NB: The network service may read the list at any time, so it only ever sees a whole one.
    TRY(Core::System::rename(temporary_path, path));
    return {};
}

static HashMap<u64, NonnullRefPtr<Requests::Request>>& requests_in_flight()
{
    static HashMap<u64, NonnullRefPtr<Requests::Request>> requests;
    return requests;
}

static void fetch(StringView url_string, Function<void(Optional<ByteBuffer>)> callback)
{
    static u64 next_request_id = 0;
    auto client = Application::request_server_client();
    auto url = URL::Parser::basic_parse(url_string);
    if (client.is_error() || !url.has_value()) {
        callback({});
        return;
    }
    auto headers = HTTP::HeaderList::create();
    headers->set({ "User-Agent"sv, Web::default_user_agent });
    auto request = client.value()->start_request("GET"sv, *url, {}, *headers, {}, HTTP::CacheMode::NoStore, HTTP::Cookie::IncludeCredentials::No);
    if (!request) {
        callback({});
        return;
    }
    auto request_id = next_request_id++;
    requests_in_flight().set(request_id, *request);
    request->set_buffered_request_finished_callback([request_id, callback = move(callback)](u64, Requests::RequestTimingInfo const&, Optional<Requests::NetworkError> const& network_error, NonnullRefPtr<HTTP::HeaderList>, Optional<u32> response_code, Optional<String>, Requests::CacheState, Core::ImmutableBytes payload) mutable {
        Core::deferred_invoke([request_id] { requests_in_flight().remove(request_id); });
        if (network_error.has_value() || response_code != 200u || payload.bytes().size() > maximum_list_size) {
            callback({});
            return;
        }
        auto body = ByteBuffer::copy(payload.bytes());
        callback(body.is_error() ? Optional<ByteBuffer> {} : body.release_value());
    });
}

void update(StringView profile_data_directory, Force force, Function<void(UpdateResult)> on_done)
{
    using Kind = UpdateResult::Kind;
    // NB: Google updates the list now and then; once a day is plenty, and a fresh list is not fetched again.
    auto fetched_path = LexicalPath::join(directory_in_profile(profile_data_directory), file_name).string();
    if (auto status = Core::System::stat(fetched_path); force == Force::No && !status.is_error() && UnixDateTime::now() - UnixDateTime::from_seconds_since_epoch(status.value().st_mtime) < fetch_interval) {
        on_done({ Kind::Skipped, {} });
        return;
    }
    auto current = newest_log_list(profile_data_directory);

    fetch(log_list_url, [directory = ByteString { profile_data_directory }, current = move(current), on_done = move(on_done)](Optional<ByteBuffer> json) mutable {
        if (!json.has_value()) {
            on_done({ Kind::Failed, "Google war nicht erreichbar"sv });
            return;
        }
        fetch(signature_url, [directory = move(directory), current = move(current), json = json.release_value(), on_done = move(on_done)](Optional<ByteBuffer> signature) mutable {
            if (!signature.has_value()) {
                on_done({ Kind::Failed, "Die Signatur der Liste war nicht abrufbar"sv });
                return;
            }
            auto converted = verify_and_convert(json, *signature);
            if (converted.is_error()) {
                dbgln("Certificate Transparency: The fetched log list was refused: {}", converted.error());
                on_done({ Kind::Failed, "Die Liste trägt keine gültige Signatur von Google"sv });
                return;
            }
            auto date = date_of(converted.value());
            // A list older than the one the profile has, though signed, never replaces it: an attacker could otherwise
            // hand back an old list that lacks logs added since.
            auto kept = read_log_list(LexicalPath::join(directory_in_profile(directory), file_name).string());
            if (kept.has_value() && date.has_value() && *date < kept->date) {
                on_done({ Kind::AlreadyCurrent, {} });
                return;
            }
            // NB: Even a list no newer than the bundled one is kept, so the day passes before the next fetch.
            if (auto result = store(directory, converted.value()); result.is_error()) {
                dbgln("Certificate Transparency: The log list could not be stored: {}", result.error());
                on_done({ Kind::Failed, "Die Liste ließ sich nicht im Profil speichern"sv });
                return;
            }
            auto is_newer = !current.has_value() || (date.has_value() && *date > current->date);
            on_done({ is_newer ? Kind::Updated : Kind::AlreadyCurrent, {} });
        });
    });
}

}
