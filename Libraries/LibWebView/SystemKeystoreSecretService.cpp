/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/ScopeGuard.h>
#include <AK/Time.h>
#include <AK/Vector.h>
#include <LibWebView/SystemKeystore.h>

#include <dbus/dbus.h>

// https://specifications.freedesktop.org/secret-service-spec/latest/
namespace WebView::SystemKeystore {

static constexpr auto service_name = "org.freedesktop.secrets";
static constexpr auto service_path = "/org/freedesktop/secrets";
static constexpr auto default_collection_path = "/org/freedesktop/secrets/aliases/default";
static constexpr auto application_attribute = "dumango-browser";
// The longest the browser waits for the user to unlock the keystore, or for the service to answer.
static constexpr int reply_timeout_ms = 25'000;
static constexpr auto prompt_timeout = AK::Duration::from_seconds(120);

class Connection {
public:
    static ErrorOr<Connection> open()
    {
        DBusError error;
        dbus_error_init(&error);
        auto* connection = dbus_bus_get_private(DBUS_BUS_SESSION, &error);
        if (!connection) {
            dbus_error_free(&error);
            return Error::from_string_literal("No session bus");
        }
        dbus_connection_set_exit_on_disconnect(connection, FALSE);
        return Connection { connection };
    }

    Connection(Connection&& other)
        : m_connection(exchange(other.m_connection, nullptr))
    {
    }

    ~Connection()
    {
        if (!m_connection)
            return;
        dbus_connection_close(m_connection);
        dbus_connection_unref(m_connection);
    }

    ErrorOr<DBusMessage*> call(DBusMessage* message)
    {
        ScopeGuard unref_message = [&] { dbus_message_unref(message); };
        DBusError error;
        dbus_error_init(&error);
        auto* reply = dbus_connection_send_with_reply_and_block(m_connection, message, reply_timeout_ms, &error);
        if (!reply) {
            dbus_error_free(&error);
            return Error::from_string_literal("The Secret Service did not answer");
        }
        return reply;
    }

    // Runs the prompt the service asked for, such as unlocking the keystore, and waits until the user answered it.
    ErrorOr<void> run_prompt(StringView prompt_path)
    {
        if (prompt_path == "/"sv)
            return {};

        auto path = prompt_path.to_byte_string();
        auto match = ByteString::formatted("type='signal',interface='org.freedesktop.Secret.Prompt',member='Completed',path='{}'", path);
        dbus_bus_add_match(m_connection, match.characters(), nullptr);
        ScopeGuard remove_match = [&] { dbus_bus_remove_match(m_connection, match.characters(), nullptr); };

        auto* message = dbus_message_new_method_call(service_name, path.characters(), "org.freedesktop.Secret.Prompt", "Prompt");
        char const* window_id = "";
        dbus_message_append_args(message, DBUS_TYPE_STRING, &window_id, DBUS_TYPE_INVALID);
        dbus_message_unref(TRY(call(message)));

        auto deadline = MonotonicTime::now() + prompt_timeout;
        while (MonotonicTime::now() < deadline) {
            dbus_connection_read_write(m_connection, 250);
            while (auto* signal = dbus_connection_pop_message(m_connection)) {
                ScopeGuard unref_signal = [&] { dbus_message_unref(signal); };
                if (!dbus_message_is_signal(signal, "org.freedesktop.Secret.Prompt", "Completed") || path != dbus_message_get_path(signal))
                    continue;
                dbus_bool_t dismissed = TRUE;
                DBusMessageIter iterator;
                if (dbus_message_iter_init(signal, &iterator) && dbus_message_iter_get_arg_type(&iterator) == DBUS_TYPE_BOOLEAN)
                    dbus_message_iter_get_basic(&iterator, &dismissed);
                if (dismissed)
                    return Error::from_string_literal("The user did not unlock the keystore");
                return {};
            }
        }
        return Error::from_string_literal("The keystore was not unlocked in time");
    }

private:
    explicit Connection(DBusConnection* connection)
        : m_connection(connection)
    {
    }

    DBusConnection* m_connection { nullptr };
};

struct Attribute {
    ByteString key;
    ByteString value;
};

static void append_attribute_dictionary(DBusMessageIter& iterator, Vector<Attribute> const& attributes)
{
    DBusMessageIter dictionary;
    dbus_message_iter_open_container(&iterator, DBUS_TYPE_ARRAY, "{ss}", &dictionary);
    for (auto const& attribute : attributes) {
        DBusMessageIter entry;
        auto const* key = attribute.key.characters();
        auto const* value = attribute.value.characters();
        dbus_message_iter_open_container(&dictionary, DBUS_TYPE_DICT_ENTRY, nullptr, &entry);
        dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &key);
        dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &value);
        dbus_message_iter_close_container(&dictionary, &entry);
    }
    dbus_message_iter_close_container(&iterator, &dictionary);
}

static Vector<Attribute> attributes_for(StringView name, StringView profile)
{
    return { { "application", application_attribute }, { "secret", name }, { "profile", profile } };
}

static void append_attributes(DBusMessageIter& iterator, StringView name, StringView profile)
{
    append_attribute_dictionary(iterator, attributes_for(name, profile));
}

static Vector<ByteString> read_object_paths(DBusMessageIter& iterator)
{
    Vector<ByteString> paths;
    if (dbus_message_iter_get_arg_type(&iterator) != DBUS_TYPE_ARRAY)
        return paths;
    DBusMessageIter array;
    dbus_message_iter_recurse(&iterator, &array);
    while (dbus_message_iter_get_arg_type(&array) == DBUS_TYPE_OBJECT_PATH) {
        char const* path = nullptr;
        dbus_message_iter_get_basic(&array, &path);
        paths.append(path);
        dbus_message_iter_next(&array);
    }
    return paths;
}

static ByteString read_object_path(DBusMessageIter& iterator)
{
    char const* path = "/";
    if (dbus_message_iter_get_arg_type(&iterator) == DBUS_TYPE_OBJECT_PATH)
        dbus_message_iter_get_basic(&iterator, &path);
    return path;
}

// A session that hands secrets over in the clear, which the session bus keeps to the user's own processes.
static ErrorOr<ByteString> open_session(Connection& connection)
{
    auto* message = dbus_message_new_method_call(service_name, service_path, "org.freedesktop.Secret.Service", "OpenSession");
    DBusMessageIter iterator;
    dbus_message_iter_init_append(message, &iterator);
    char const* algorithm = "plain";
    dbus_message_iter_append_basic(&iterator, DBUS_TYPE_STRING, &algorithm);
    DBusMessageIter variant;
    dbus_message_iter_open_container(&iterator, DBUS_TYPE_VARIANT, "s", &variant);
    char const* empty = "";
    dbus_message_iter_append_basic(&variant, DBUS_TYPE_STRING, &empty);
    dbus_message_iter_close_container(&iterator, &variant);

    auto* reply = TRY(connection.call(message));
    ScopeGuard unref_reply = [&] { dbus_message_unref(reply); };
    DBusMessageIter result;
    if (!dbus_message_iter_init(reply, &result) || !dbus_message_iter_next(&result))
        return Error::from_string_literal("Unexpected answer to OpenSession");
    return read_object_path(result);
}

// The items holding the secret, unlocked first if the keystore is locked.
static ErrorOr<Vector<ByteString>> find_items(Connection& connection, Vector<Attribute> const& attributes)
{
    auto* message = dbus_message_new_method_call(service_name, service_path, "org.freedesktop.Secret.Service", "SearchItems");
    DBusMessageIter iterator;
    dbus_message_iter_init_append(message, &iterator);
    append_attribute_dictionary(iterator, attributes);

    auto* reply = TRY(connection.call(message));
    ScopeGuard unref_reply = [&] { dbus_message_unref(reply); };
    DBusMessageIter result;
    if (!dbus_message_iter_init(reply, &result))
        return Error::from_string_literal("Unexpected answer to SearchItems");
    auto unlocked = read_object_paths(result);
    dbus_message_iter_next(&result);
    auto locked = read_object_paths(result);
    if (locked.is_empty())
        return unlocked;

    auto* unlock = dbus_message_new_method_call(service_name, service_path, "org.freedesktop.Secret.Service", "Unlock");
    DBusMessageIter unlock_iterator;
    dbus_message_iter_init_append(unlock, &unlock_iterator);
    DBusMessageIter paths;
    dbus_message_iter_open_container(&unlock_iterator, DBUS_TYPE_ARRAY, "o", &paths);
    for (auto const& path : locked) {
        auto const* characters = path.characters();
        dbus_message_iter_append_basic(&paths, DBUS_TYPE_OBJECT_PATH, &characters);
    }
    dbus_message_iter_close_container(&unlock_iterator, &paths);

    auto* unlock_reply = TRY(connection.call(unlock));
    ScopeGuard unref_unlock_reply = [&] { dbus_message_unref(unlock_reply); };
    DBusMessageIter unlock_result;
    if (dbus_message_iter_init(unlock_reply, &unlock_result) && dbus_message_iter_next(&unlock_result))
        TRY(connection.run_prompt(read_object_path(unlock_result)));

    unlocked.extend(move(locked));
    return unlocked;
}

static void append_secret(DBusMessageIter& iterator, StringView session, ReadonlyBytes secret)
{
    auto session_path = session.to_byte_string();
    auto const* session_characters = session_path.characters();
    DBusMessageIter structure;
    dbus_message_iter_open_container(&iterator, DBUS_TYPE_STRUCT, nullptr, &structure);
    dbus_message_iter_append_basic(&structure, DBUS_TYPE_OBJECT_PATH, &session_characters);
    DBusMessageIter parameters;
    dbus_message_iter_open_container(&structure, DBUS_TYPE_ARRAY, "y", &parameters);
    dbus_message_iter_close_container(&structure, &parameters);
    DBusMessageIter value;
    dbus_message_iter_open_container(&structure, DBUS_TYPE_ARRAY, "y", &value);
    auto const* bytes = secret.data();
    dbus_message_iter_append_fixed_array(&value, DBUS_TYPE_BYTE, &bytes, static_cast<int>(secret.size()));
    dbus_message_iter_close_container(&structure, &value);
    char const* content_type = "application/octet-stream";
    dbus_message_iter_append_basic(&structure, DBUS_TYPE_STRING, &content_type);
    dbus_message_iter_close_container(&iterator, &structure);
}

bool is_available()
{
    auto connection = Connection::open();
    if (connection.is_error())
        return false;
    return !open_session(connection.value()).is_error();
}

static ErrorOr<Optional<ByteBuffer>> load_secret_with(Vector<Attribute> const& attributes)
{
    auto connection = TRY(Connection::open());
    auto session = TRY(open_session(connection));
    auto items = TRY(find_items(connection, attributes));
    if (items.is_empty())
        return OptionalNone {};

    auto* message = dbus_message_new_method_call(service_name, items.first().characters(), "org.freedesktop.Secret.Item", "GetSecret");
    auto const* session_characters = session.characters();
    dbus_message_append_args(message, DBUS_TYPE_OBJECT_PATH, &session_characters, DBUS_TYPE_INVALID);
    auto* reply = TRY(connection.call(message));
    ScopeGuard unref_reply = [&] { dbus_message_unref(reply); };

    // (oayays): the session, the parameters, the value and its content type.
    DBusMessageIter iterator;
    if (!dbus_message_iter_init(reply, &iterator) || dbus_message_iter_get_arg_type(&iterator) != DBUS_TYPE_STRUCT)
        return Error::from_string_literal("Unexpected answer to GetSecret");
    DBusMessageIter structure;
    dbus_message_iter_recurse(&iterator, &structure);
    dbus_message_iter_next(&structure);
    dbus_message_iter_next(&structure);
    if (dbus_message_iter_get_arg_type(&structure) != DBUS_TYPE_ARRAY)
        return Error::from_string_literal("Unexpected secret");
    DBusMessageIter value;
    dbus_message_iter_recurse(&structure, &value);
    u8 const* bytes = nullptr;
    int length = 0;
    dbus_message_iter_get_fixed_array(&value, &bytes, &length);
    return TRY(ByteBuffer::copy(bytes, length));
}

ErrorOr<Optional<ByteBuffer>> load_secret(StringView name, StringView profile)
{
    return load_secret_with(attributes_for(name, profile));
}

ErrorOr<Optional<ByteBuffer>> load_application_secret(StringView application)
{
    return load_secret_with({ { "application", application } });
}

ErrorOr<void> store_secret(StringView name, StringView profile, StringView label, ReadonlyBytes secret)
{
    auto connection = TRY(Connection::open());
    auto session = TRY(open_session(connection));

    auto* message = dbus_message_new_method_call(service_name, default_collection_path, "org.freedesktop.Secret.Collection", "CreateItem");
    DBusMessageIter iterator;
    dbus_message_iter_init_append(message, &iterator);

    // a{sv}: the item's label and attributes.
    DBusMessageIter properties;
    dbus_message_iter_open_container(&iterator, DBUS_TYPE_ARRAY, "{sv}", &properties);
    {
        DBusMessageIter entry;
        dbus_message_iter_open_container(&properties, DBUS_TYPE_DICT_ENTRY, nullptr, &entry);
        char const* key = "org.freedesktop.Secret.Item.Label";
        dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &key);
        DBusMessageIter variant;
        dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "s", &variant);
        auto label_string = label.to_byte_string();
        auto const* label_characters = label_string.characters();
        dbus_message_iter_append_basic(&variant, DBUS_TYPE_STRING, &label_characters);
        dbus_message_iter_close_container(&entry, &variant);
        dbus_message_iter_close_container(&properties, &entry);
    }
    {
        DBusMessageIter entry;
        dbus_message_iter_open_container(&properties, DBUS_TYPE_DICT_ENTRY, nullptr, &entry);
        char const* key = "org.freedesktop.Secret.Item.Attributes";
        dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &key);
        DBusMessageIter variant;
        dbus_message_iter_open_container(&entry, DBUS_TYPE_VARIANT, "a{ss}", &variant);
        append_attributes(variant, name, profile);
        dbus_message_iter_close_container(&entry, &variant);
        dbus_message_iter_close_container(&properties, &entry);
    }
    dbus_message_iter_close_container(&iterator, &properties);

    append_secret(iterator, session, secret);
    dbus_bool_t replace = TRUE;
    dbus_message_iter_append_basic(&iterator, DBUS_TYPE_BOOLEAN, &replace);

    auto* reply = TRY(connection.call(message));
    ScopeGuard unref_reply = [&] { dbus_message_unref(reply); };
    DBusMessageIter result;
    if (!dbus_message_iter_init(reply, &result))
        return Error::from_string_literal("Unexpected answer to CreateItem");
    auto item = read_object_path(result);
    dbus_message_iter_next(&result);
    auto prompt = read_object_path(result);

    // A locked collection asks the user to unlock it first, and creates the item once the user did.
    if (item == "/"sv) {
        TRY(connection.run_prompt(prompt));
        auto stored = TRY(load_secret(name, profile));
        if (!stored.has_value() || stored->bytes() != secret)
            return Error::from_string_literal("The secret was not stored");
    }
    return {};
}

ErrorOr<void> remove_secret(StringView name, StringView profile)
{
    auto connection = TRY(Connection::open());
    for (auto const& item : TRY(find_items(connection, attributes_for(name, profile)))) {
        auto* message = dbus_message_new_method_call(service_name, item.characters(), "org.freedesktop.Secret.Item", "Delete");
        auto* reply = TRY(connection.call(message));
        ScopeGuard unref_reply = [&] { dbus_message_unref(reply); };
        DBusMessageIter result;
        if (dbus_message_iter_init(reply, &result))
            TRY(connection.run_prompt(read_object_path(result)));
    }
    return {};
}

}
