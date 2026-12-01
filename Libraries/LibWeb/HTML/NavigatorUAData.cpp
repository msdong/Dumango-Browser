/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibGC/Heap.h>
#include <LibJS/Runtime/Array.h>
#include <LibJS/Runtime/Object.h>
#include <LibJS/Runtime/PrimitiveString.h>
#include <LibWeb/Fetch/Infrastructure/HTTP.h>
#include <LibWeb/HTML/NavigatorUAData.h>
#include <LibWeb/HTML/Scripting/Environments.h>
#include <LibWeb/HTML/Window.h>
#include <LibWeb/Loader/LoaderConfig.h>
#include <LibWeb/WebIDL/Promise.h>

namespace Web::HTML {

GC_DEFINE_ALLOCATOR(NavigatorUAData);

GC::Ref<NavigatorUAData> NavigatorUAData::create(Window& window)
{
    return GC::Heap::the().allocate<NavigatorUAData>(window);
}

NavigatorUAData::NavigatorUAData(Window& window)
    : m_window(window)
{
}

void NavigatorUAData::visit_edges(GC::Cell::Visitor& visitor)
{
    Base::visit_edges(visitor);
    visitor.visit(m_window);
    visitor.visit(m_brands);
}

ByteString NavigatorUAData::user_agent() const
{
    auto user_agent = Fetch::Infrastructure::environment_default_user_agent_value(current_loader_config()->config, relevant_settings_object(*m_window));
    return user_agent.to_byte_string();
}

// The major version of the Chrome the User-Agent string names.
ByteString NavigatorUAData::major_version() const
{
    auto user_agent = this->user_agent();
    auto index = user_agent.find("Chrome/"sv);
    if (!index.has_value())
        return "0";
    auto rest = user_agent.substring_view(*index + 7);
    size_t length = 0;
    while (length < rest.length() && is_ascii_digit(rest[length]))
        ++length;
    return length ? ByteString { rest.substring_view(0, length) } : ByteString { "0" };
}

// https://wicg.github.io/ua-client-hints/#create-brands
// Chrome lists Chromium, Google Chrome and a made-up brand, in an order that changes with each version; the browser
// names Chromium and the made-up brand, which a page that looks for Chromium finds.
GC::Ref<JS::Array> NavigatorUAData::create_brand_list(bool full_versions) const
{
    auto& realm = relevant_settings_object(*m_window).realm();
    auto& vm = realm.vm();
    auto major = major_version();
    auto version = full_versions ? ByteString::formatted("{}.0.0.0", major) : major;
    auto list = MUST(JS::Array::create(realm, 0));
    auto add = [&](StringView brand, StringView brand_version) {
        auto object = JS::Object::create(realm, realm.intrinsics().object_prototype());
        MUST(object->create_data_property_or_throw("brand"_utf16_fly_string, JS::PrimitiveString::create(vm, Utf16String::from_utf8(brand))));
        MUST(object->create_data_property_or_throw("version"_utf16_fly_string, JS::PrimitiveString::create(vm, Utf16String::from_utf8(brand_version))));
        MUST(object->set_integrity_level(JS::Object::IntegrityLevel::Frozen));
        MUST(list->create_data_property_or_throw(list->indexed_array_like_size(), object));
    };
    add("Not_A Brand"sv, full_versions ? "24.0.0.0"sv : "24"sv);
    add("Chromium"sv, version);
    MUST(list->set_integrity_level(JS::Object::IntegrityLevel::Frozen));
    return list;
}

// https://wicg.github.io/ua-client-hints/#dom-navigatoruadata-brands
JS::Value NavigatorUAData::brands()
{
    if (!m_brands)
        m_brands = create_brand_list(false);
    return m_brands;
}

// https://wicg.github.io/ua-client-hints/#dom-navigatoruadata-mobile
bool NavigatorUAData::mobile() const
{
    return user_agent().contains("Mobile"sv);
}

// https://wicg.github.io/ua-client-hints/#dom-navigatoruadata-platform
Utf16String NavigatorUAData::platform() const
{
    auto user_agent = this->user_agent();
    if (user_agent.contains("Windows"sv))
        return "Windows"_utf16;
    if (user_agent.contains("Android"sv))
        return "Android"_utf16;
    if (user_agent.contains("iPhone"sv) || user_agent.contains("iPad"sv))
        return "iOS"_utf16;
    if (user_agent.contains("Macintosh"sv))
        return "macOS"_utf16;
    if (user_agent.contains("CrOS"sv))
        return "Chrome OS"_utf16;
    return "Linux"_utf16;
}

// https://wicg.github.io/ua-client-hints/#dom-navigatoruadata-gethighentropyvalues
// NB: The values are those Chrome reports with its User-Agent reduction, taken from the frozen User-Agent string: they
//     tell a page nothing more about the device than that string does.
GC::Ref<WebIDL::Promise> NavigatorUAData::get_high_entropy_values(Vector<Utf16String> const& hints)
{
    auto& realm = relevant_settings_object(*m_window).realm();
    auto& vm = realm.vm();
    auto result = JS::Object::create(realm, realm.intrinsics().object_prototype());
    auto set = [&](StringView name, JS::Value value) {
        MUST(result->create_data_property_or_throw(Utf16FlyString::from_utf8(name), value));
    };
    auto string = [&](StringView text) { return JS::PrimitiveString::create(vm, Utf16String::from_utf8(text)); };

    set("brands"sv, brands());
    set("mobile"sv, JS::Value(mobile()));
    set("platform"sv, JS::PrimitiveString::create(vm, platform()));

    auto user_agent = this->user_agent();
    for (auto const& hint : hints) {
        auto name = hint.to_utf8();
        if (name == "architecture"sv)
            set("architecture"sv, string(user_agent.contains("arm"sv) || user_agent.contains("aarch64"sv) ? "arm"sv : "x86"sv));
        else if (name == "bitness"sv)
            set("bitness"sv, string("64"sv));
        else if (name == "formFactors"sv) {
            auto form_factors = MUST(JS::Array::create(realm, 0));
            MUST(form_factors->create_data_property_or_throw(0, string(mobile() ? "Mobile"sv : "Desktop"sv)));
            set("formFactors"sv, form_factors);
        } else if (name == "fullVersionList"sv)
            set("fullVersionList"sv, create_brand_list(true));
        else if (name == "model"sv)
            set("model"sv, string(""sv));
        else if (name == "platformVersion"sv)
            set("platformVersion"sv, string(platform() == "Windows"_utf16 ? "10.0.0"sv : platform() == "macOS"_utf16 ? "10.15.7"sv : ""sv));
        else if (name == "uaFullVersion"sv)
            set("uaFullVersion"sv, string(ByteString::formatted("{}.0.0.0", major_version())));
        else if (name == "wow64"sv)
            set("wow64"sv, JS::Value(false));
    }

    auto promise = WebIDL::create_promise(realm);
    WebIDL::resolve_promise(realm, promise, result);
    return promise;
}

// https://wicg.github.io/ua-client-hints/#dom-navigatoruadata-tojson
JS::Value NavigatorUAData::to_json()
{
    auto& realm = relevant_settings_object(*m_window).realm();
    auto result = JS::Object::create(realm, realm.intrinsics().object_prototype());
    MUST(result->create_data_property_or_throw("brands"_utf16_fly_string, brands()));
    MUST(result->create_data_property_or_throw("mobile"_utf16_fly_string, JS::Value(mobile())));
    MUST(result->create_data_property_or_throw("platform"_utf16_fly_string, JS::PrimitiveString::create(realm.vm(), platform())));
    return result;
}

}
