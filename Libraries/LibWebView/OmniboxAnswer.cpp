/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/CharacterTypes.h>
#include <AK/Math.h>
#include <AK/StringBuilder.h>
#include <AK/Utf8View.h>
#include <AK/Vector.h>
#include <LibWebView/OmniboxAnswer.h>
#include <math.h>

namespace WebView {

// Answers are worked out on every key press, so the input they look at is kept short.
static constexpr size_t maximum_input_length = 200;
static constexpr size_t maximum_tokens = 120;
static constexpr int maximum_nesting = 32;

namespace {

enum class TokenType : u8 {
    Number,
    Name,
    Plus,
    Minus,
    Times,
    Divide,
    Power,
    Percent,
    Factorial,
    Squared,
    Cubed,
    Root,
    OpenParenthesis,
    CloseParenthesis,
};

struct Token {
    TokenType type;
    double number { 0 };
    String name;
};

// The text between the tokens is only ever white space; anything else makes the input no calculation.
Optional<Vector<Token>> tokenize(StringView input)
{
    Vector<Token> tokens;
    Utf8View view { input };
    auto it = view.begin();

    auto peek = [&](size_t offset = 0) -> u32 {
        auto copy = it;
        for (size_t i = 0; i < offset && copy != view.end(); ++i)
            ++copy;
        return copy == view.end() ? 0 : *copy;
    };

    while (it != view.end()) {
        if (tokens.size() > maximum_tokens)
            return {};
        auto code_point = *it;
        if (is_ascii_space(code_point) || code_point == 0xA0 || code_point == 0x202F) {
            ++it;
            continue;
        }

        if (is_ascii_digit(code_point) || ((code_point == '.' || code_point == ',') && is_ascii_digit(peek(1)))) {
            StringBuilder digits;
            bool has_separator = false;
            while (it != view.end()) {
                auto c = *it;
                if (is_ascii_digit(c)) {
                    digits.append(static_cast<char>(c));
                } else if ((c == '.' || c == ',') && !has_separator && is_ascii_digit(peek(1))) {
                    has_separator = true;
                    digits.append('.');
                } else {
                    break;
                }
                ++it;
            }
            // A number such as 1.000.000 or 1.2.3 is not one this understands.
            if (it != view.end() && (*it == '.' || *it == ',') && is_ascii_digit(peek(1)))
                return {};
            // Powers of ten: 1e6, 2,5E-3.
            if (it != view.end() && (*it == 'e' || *it == 'E')) {
                auto next = peek(1);
                auto after_sign = peek(2);
                if (is_ascii_digit(next) || ((next == '+' || next == '-') && is_ascii_digit(after_sign))) {
                    digits.append('e');
                    ++it;
                    if (*it == '+' || *it == '-') {
                        digits.append(static_cast<char>(*it));
                        ++it;
                    }
                    while (it != view.end() && is_ascii_digit(*it)) {
                        digits.append(static_cast<char>(*it));
                        ++it;
                    }
                }
            }
            auto text = digits.to_byte_string();
            // NB: Not strtod, which reads the decimal separator of the process's locale.
            auto value = text.view().to_number<double>(TrimWhitespace::No);
            if (!value.has_value() || !isfinite(*value))
                return {};
            tokens.append({ TokenType::Number, *value, {} });
            continue;
        }

        if (is_ascii_alpha(code_point) || code_point == 0x03C0 /* π */ || code_point == 0x00B5 /* µ */) {
            StringBuilder name;
            while (it != view.end() && (is_ascii_alpha(*it) || *it == 0x03C0 || *it == 0x00B5)) {
                name.append_code_point(to_ascii_lowercase(*it));
                ++it;
            }
            tokens.append({ TokenType::Name, 0, MUST(name.to_string()) });
            continue;
        }

        TokenType type;
        switch (code_point) {
        case '+':
            type = TokenType::Plus;
            break;
        case '-':
        case 0x2212: // −
        case 0x2013: // –
            type = TokenType::Minus;
            break;
        case '*':
        case 0x00D7: // ×
        case 0x00B7: // ·
        case 0x22C5: // ⋅
            type = TokenType::Times;
            break;
        case '/':
        case ':':
        case 0x00F7: // ÷
            type = TokenType::Divide;
            break;
        case '^':
            type = TokenType::Power;
            break;
        case '%':
            type = TokenType::Percent;
            break;
        case '!':
            type = TokenType::Factorial;
            break;
        case 0x00B2: // ²
            type = TokenType::Squared;
            break;
        case 0x00B3: // ³
            type = TokenType::Cubed;
            break;
        case 0x221A: // √
            type = TokenType::Root;
            break;
        case '(':
        case '[':
            type = TokenType::OpenParenthesis;
            break;
        case ')':
        case ']':
            type = TokenType::CloseParenthesis;
            break;
        default:
            return {};
        }
        // NB: "**" is a power, as in many programming languages.
        if (type == TokenType::Times && code_point == '*' && peek(1) == '*') {
            ++it;
            type = TokenType::Power;
        }
        tokens.append({ type, 0, {} });
        ++it;
    }
    return tokens;
}

class Parser {
public:
    explicit Parser(Vector<Token> const& tokens)
        : m_tokens(tokens)
    {
    }

    Optional<double> parse()
    {
        auto value = expression();
        if (!value.has_value() || m_position != m_tokens.size() || !isfinite(*value))
            return {};
        return value;
    }

    bool did_calculate() const { return m_operations > 0; }

private:
    Token const* current() const { return m_position < m_tokens.size() ? &m_tokens[m_position] : nullptr; }
    bool at(TokenType type) const { return current() && current()->type == type; }
    bool at_name(StringView name) const { return at(TokenType::Name) && current()->name == name; }

    Optional<double> expression()
    {
        if (++m_depth > maximum_nesting)
            return {};
        auto value = term();
        while (value.has_value() && (at(TokenType::Plus) || at(TokenType::Minus))) {
            auto is_plus = at(TokenType::Plus);
            ++m_position;
            auto right = term();
            if (!right.has_value())
                return {};
            // "200 + 10 %" adds ten percent of 200, as on a pocket calculator.
            if (m_last_was_percent)
                *right *= *value;
            value = is_plus ? *value + *right : *value - *right;
            ++m_operations;
        }
        --m_depth;
        return value;
    }

    Optional<double> term()
    {
        auto value = unary();
        while (value.has_value() && (at(TokenType::Times) || at(TokenType::Divide) || at_name("mod"sv))) {
            auto kind = current()->type;
            auto is_modulo = at_name("mod"sv);
            ++m_position;
            auto right = unary();
            if (!right.has_value())
                return {};
            if (is_modulo) {
                if (*right == 0)
                    return {};
                value = fmod(*value, *right);
            } else if (kind == TokenType::Times) {
                value = *value * *right;
            } else {
                if (*right == 0)
                    return {};
                value = *value / *right;
            }
            m_last_was_percent = false;
            ++m_operations;
        }
        return value;
    }

    Optional<double> unary()
    {
        if (at(TokenType::Minus) || at(TokenType::Plus)) {
            auto negate = at(TokenType::Minus);
            ++m_position;
            if (++m_depth > maximum_nesting)
                return {};
            auto value = unary();
            --m_depth;
            if (!value.has_value())
                return {};
            return negate ? -*value : *value;
        }
        return power();
    }

    Optional<double> power()
    {
        auto base = postfix();
        if (!base.has_value() || !at(TokenType::Power))
            return base;
        ++m_position;
        if (++m_depth > maximum_nesting)
            return {};
        auto exponent = unary();
        --m_depth;
        if (!exponent.has_value())
            return {};
        ++m_operations;
        m_last_was_percent = false;
        return pow(*base, *exponent);
    }

    Optional<double> postfix()
    {
        auto value = primary();
        m_last_was_percent = false;
        while (value.has_value()) {
            if (at(TokenType::Factorial)) {
                ++m_position;
                if (*value < 0 || *value > 170 || *value != floor(*value))
                    return {};
                double result = 1;
                for (int i = 2; i <= static_cast<int>(*value); ++i)
                    result *= i;
                value = result;
            } else if (at(TokenType::Percent)) {
                ++m_position;
                value = *value / 100;
                m_last_was_percent = true;
            } else if (at(TokenType::Squared)) {
                ++m_position;
                value = *value * *value;
            } else if (at(TokenType::Cubed)) {
                ++m_position;
                value = *value * *value * *value;
            } else {
                break;
            }
            ++m_operations;
        }
        return value;
    }

    Optional<double> argument()
    {
        // A function takes its argument in parentheses, or directly: "sqrt 2", "√2".
        if (++m_depth > maximum_nesting)
            return {};
        auto value = at(TokenType::OpenParenthesis) ? primary() : postfix();
        --m_depth;
        return value;
    }

    Optional<double> primary()
    {
        auto const* token = current();
        if (!token)
            return {};

        if (token->type == TokenType::Number) {
            ++m_position;
            return token->number;
        }

        if (token->type == TokenType::OpenParenthesis) {
            ++m_position;
            auto value = expression();
            if (!value.has_value() || !at(TokenType::CloseParenthesis))
                return {};
            ++m_position;
            return value;
        }

        if (token->type == TokenType::Root) {
            ++m_position;
            auto value = argument();
            if (!value.has_value() || *value < 0)
                return {};
            ++m_operations;
            return sqrt(*value);
        }

        if (token->type != TokenType::Name)
            return {};

        auto const& name = token->name;
        if (name == "pi"sv || name == "π"sv) {
            ++m_position;
            return AK::Pi<double>;
        }
        if (name == "e"sv) {
            ++m_position;
            return AK::E<double>;
        }

        using Function = double (*)(double);
        struct NamedFunction {
            StringView name;
            Function function;
            bool needs_positive;
        };
        static constexpr NamedFunction functions[] = {
            { "sqrt"sv, [](double x) { return sqrt(x); }, false },
            { "wurzel"sv, [](double x) { return sqrt(x); }, false },
            { "sin"sv, [](double x) { return sin(x); }, false },
            { "cos"sv, [](double x) { return cos(x); }, false },
            { "tan"sv, [](double x) { return tan(x); }, false },
            { "asin"sv, [](double x) { return asin(x); }, false },
            { "acos"sv, [](double x) { return acos(x); }, false },
            { "atan"sv, [](double x) { return atan(x); }, false },
            { "ln"sv, [](double x) { return log(x); }, true },
            { "log"sv, [](double x) { return log10(x); }, true },
            { "lg"sv, [](double x) { return log10(x); }, true },
            { "abs"sv, [](double x) { return fabs(x); }, false },
            { "exp"sv, [](double x) { return exp(x); }, false },
        };
        for (auto const& function : functions) {
            if (name != function.name)
                continue;
            ++m_position;
            auto value = argument();
            if (!value.has_value())
                return {};
            if (function.needs_positive && *value <= 0)
                return {};
            if ((name == "sqrt"sv || name == "wurzel"sv) && *value < 0)
                return {};
            ++m_operations;
            auto result = function.function(*value);
            if (!isfinite(result))
                return {};
            return result;
        }
        return {};
    }

    Vector<Token> const& m_tokens;
    size_t m_position { 0 };
    int m_depth { 0 };
    size_t m_operations { 0 };
    bool m_last_was_percent { false };
};

enum class UnitCategory : u8 {
    Length,
    Mass,
    Volume,
    Temperature,
    Speed,
    Area,
    Data,
    Time,
    Energy,
    Pressure,
    Power,
};

struct Unit {
    StringView symbol;
    UnitCategory category;
    // The size of the unit in the base unit of its category. Temperatures go through kelvin: kelvin = value * factor + offset.
    double factor;
    double offset { 0 };
};

// The names a unit is known by, all in lower case.
struct UnitName {
    StringView name;
    Unit unit;
};

constexpr Unit METRE { "m"sv, UnitCategory::Length, 1 };
constexpr Unit KILOGRAM { "kg"sv, UnitCategory::Mass, 1 };
constexpr Unit LITRE { "l"sv, UnitCategory::Volume, 1 };

static constexpr UnitName unit_names[] = {
    // Length, in metres.
    { "nm"sv, { "nm"sv, UnitCategory::Length, 1e-9 } },
    { "µm"sv, { "µm"sv, UnitCategory::Length, 1e-6 } },
    { "um"sv, { "µm"sv, UnitCategory::Length, 1e-6 } },
    { "mm"sv, { "mm"sv, UnitCategory::Length, 1e-3 } },
    { "millimeter"sv, { "mm"sv, UnitCategory::Length, 1e-3 } },
    { "cm"sv, { "cm"sv, UnitCategory::Length, 1e-2 } },
    { "zentimeter"sv, { "cm"sv, UnitCategory::Length, 1e-2 } },
    { "dm"sv, { "dm"sv, UnitCategory::Length, 1e-1 } },
    { "m"sv, METRE },
    { "meter"sv, METRE },
    { "km"sv, { "km"sv, UnitCategory::Length, 1000 } },
    { "kilometer"sv, { "km"sv, UnitCategory::Length, 1000 } },
    { "in"sv, { "in"sv, UnitCategory::Length, 0.0254 } },
    { "inch"sv, { "in"sv, UnitCategory::Length, 0.0254 } },
    { "zoll"sv, { "in"sv, UnitCategory::Length, 0.0254 } },
    { "ft"sv, { "ft"sv, UnitCategory::Length, 0.3048 } },
    { "fuß"sv, { "ft"sv, UnitCategory::Length, 0.3048 } },
    { "fuss"sv, { "ft"sv, UnitCategory::Length, 0.3048 } },
    { "feet"sv, { "ft"sv, UnitCategory::Length, 0.3048 } },
    { "foot"sv, { "ft"sv, UnitCategory::Length, 0.3048 } },
    { "yd"sv, { "yd"sv, UnitCategory::Length, 0.9144 } },
    { "yard"sv, { "yd"sv, UnitCategory::Length, 0.9144 } },
    { "mi"sv, { "mi"sv, UnitCategory::Length, 1609.344 } },
    { "meile"sv, { "mi"sv, UnitCategory::Length, 1609.344 } },
    { "meilen"sv, { "mi"sv, UnitCategory::Length, 1609.344 } },
    { "mile"sv, { "mi"sv, UnitCategory::Length, 1609.344 } },
    { "miles"sv, { "mi"sv, UnitCategory::Length, 1609.344 } },
    { "sm"sv, { "sm"sv, UnitCategory::Length, 1852 } },
    { "nmi"sv, { "sm"sv, UnitCategory::Length, 1852 } },
    { "seemeile"sv, { "sm"sv, UnitCategory::Length, 1852 } },
    { "seemeilen"sv, { "sm"sv, UnitCategory::Length, 1852 } },
    // Mass, in kilograms.
    { "mg"sv, { "mg"sv, UnitCategory::Mass, 1e-6 } },
    { "g"sv, { "g"sv, UnitCategory::Mass, 1e-3 } },
    { "gramm"sv, { "g"sv, UnitCategory::Mass, 1e-3 } },
    { "kg"sv, KILOGRAM },
    { "kilo"sv, KILOGRAM },
    { "kilogramm"sv, KILOGRAM },
    { "t"sv, { "t"sv, UnitCategory::Mass, 1000 } },
    { "tonne"sv, { "t"sv, UnitCategory::Mass, 1000 } },
    { "tonnen"sv, { "t"sv, UnitCategory::Mass, 1000 } },
    { "oz"sv, { "oz"sv, UnitCategory::Mass, 0.028349523125 } },
    { "unze"sv, { "oz"sv, UnitCategory::Mass, 0.028349523125 } },
    { "unzen"sv, { "oz"sv, UnitCategory::Mass, 0.028349523125 } },
    { "lb"sv, { "lb"sv, UnitCategory::Mass, 0.45359237 } },
    { "lbs"sv, { "lb"sv, UnitCategory::Mass, 0.45359237 } },
    { "st"sv, { "st"sv, UnitCategory::Mass, 6.35029318 } },
    { "stone"sv, { "st"sv, UnitCategory::Mass, 6.35029318 } },
    { "ct"sv, { "ct"sv, UnitCategory::Mass, 0.0002 } },
    { "karat"sv, { "ct"sv, UnitCategory::Mass, 0.0002 } },
    // Volume, in litres.
    { "ml"sv, { "ml"sv, UnitCategory::Volume, 1e-3 } },
    { "cl"sv, { "cl"sv, UnitCategory::Volume, 1e-2 } },
    { "dl"sv, { "dl"sv, UnitCategory::Volume, 1e-1 } },
    { "l"sv, LITRE },
    { "liter"sv, LITRE },
    { "hl"sv, { "hl"sv, UnitCategory::Volume, 100 } },
    { "m³"sv, { "m³"sv, UnitCategory::Volume, 1000 } },
    { "m3"sv, { "m³"sv, UnitCategory::Volume, 1000 } },
    { "cm³"sv, { "cm³"sv, UnitCategory::Volume, 1e-3 } },
    { "cm3"sv, { "cm³"sv, UnitCategory::Volume, 1e-3 } },
    { "ccm"sv, { "cm³"sv, UnitCategory::Volume, 1e-3 } },
    { "gal"sv, { "gal"sv, UnitCategory::Volume, 3.785411784 } },
    { "gallone"sv, { "gal"sv, UnitCategory::Volume, 3.785411784 } },
    { "gallonen"sv, { "gal"sv, UnitCategory::Volume, 3.785411784 } },
    { "gallon"sv, { "gal"sv, UnitCategory::Volume, 3.785411784 } },
    { "qt"sv, { "qt"sv, UnitCategory::Volume, 0.946352946 } },
    { "pt"sv, { "pt"sv, UnitCategory::Volume, 0.473176473 } },
    { "pint"sv, { "pt"sv, UnitCategory::Volume, 0.473176473 } },
    { "cup"sv, { "Tasse"sv, UnitCategory::Volume, 0.2365882365 } },
    { "cups"sv, { "Tasse"sv, UnitCategory::Volume, 0.2365882365 } },
    { "tasse"sv, { "Tasse"sv, UnitCategory::Volume, 0.2365882365 } },
    { "tassen"sv, { "Tasse"sv, UnitCategory::Volume, 0.2365882365 } },
    { "floz"sv, { "fl oz"sv, UnitCategory::Volume, 0.0295735295625 } },
    { "tl"sv, { "TL"sv, UnitCategory::Volume, 0.005 } },
    { "teelöffel"sv, { "TL"sv, UnitCategory::Volume, 0.005 } },
    { "el"sv, { "EL"sv, UnitCategory::Volume, 0.015 } },
    { "esslöffel"sv, { "EL"sv, UnitCategory::Volume, 0.015 } },
    // Temperature, through kelvin.
    { "°c"sv, { "°C"sv, UnitCategory::Temperature, 1, 273.15 } },
    { "c"sv, { "°C"sv, UnitCategory::Temperature, 1, 273.15 } },
    { "celsius"sv, { "°C"sv, UnitCategory::Temperature, 1, 273.15 } },
    { "grad"sv, { "°C"sv, UnitCategory::Temperature, 1, 273.15 } },
    { "°f"sv, { "°F"sv, UnitCategory::Temperature, 5.0 / 9.0, 273.15 - 32 * 5.0 / 9.0 } },
    { "f"sv, { "°F"sv, UnitCategory::Temperature, 5.0 / 9.0, 273.15 - 32 * 5.0 / 9.0 } },
    { "fahrenheit"sv, { "°F"sv, UnitCategory::Temperature, 5.0 / 9.0, 273.15 - 32 * 5.0 / 9.0 } },
    { "k"sv, { "K"sv, UnitCategory::Temperature, 1, 0 } },
    { "kelvin"sv, { "K"sv, UnitCategory::Temperature, 1, 0 } },
    // Speed, in metres per second.
    { "m/s"sv, { "m/s"sv, UnitCategory::Speed, 1 } },
    { "km/h"sv, { "km/h"sv, UnitCategory::Speed, 1 / 3.6 } },
    { "kmh"sv, { "km/h"sv, UnitCategory::Speed, 1 / 3.6 } },
    { "kph"sv, { "km/h"sv, UnitCategory::Speed, 1 / 3.6 } },
    { "mph"sv, { "mph"sv, UnitCategory::Speed, 0.44704 } },
    { "kn"sv, { "kn"sv, UnitCategory::Speed, 1852.0 / 3600.0 } },
    { "knoten"sv, { "kn"sv, UnitCategory::Speed, 1852.0 / 3600.0 } },
    { "ft/s"sv, { "ft/s"sv, UnitCategory::Speed, 0.3048 } },
    // Area, in square metres.
    { "mm²"sv, { "mm²"sv, UnitCategory::Area, 1e-6 } },
    { "mm2"sv, { "mm²"sv, UnitCategory::Area, 1e-6 } },
    { "cm²"sv, { "cm²"sv, UnitCategory::Area, 1e-4 } },
    { "cm2"sv, { "cm²"sv, UnitCategory::Area, 1e-4 } },
    { "m²"sv, { "m²"sv, UnitCategory::Area, 1 } },
    { "m2"sv, { "m²"sv, UnitCategory::Area, 1 } },
    { "qm"sv, { "m²"sv, UnitCategory::Area, 1 } },
    { "km²"sv, { "km²"sv, UnitCategory::Area, 1e6 } },
    { "km2"sv, { "km²"sv, UnitCategory::Area, 1e6 } },
    { "ha"sv, { "ha"sv, UnitCategory::Area, 1e4 } },
    { "hektar"sv, { "ha"sv, UnitCategory::Area, 1e4 } },
    { "ar"sv, { "a"sv, UnitCategory::Area, 100 } },
    { "acre"sv, { "acre"sv, UnitCategory::Area, 4046.8564224 } },
    { "acres"sv, { "acre"sv, UnitCategory::Area, 4046.8564224 } },
    { "ft²"sv, { "ft²"sv, UnitCategory::Area, 0.09290304 } },
    { "ft2"sv, { "ft²"sv, UnitCategory::Area, 0.09290304 } },
    { "sqft"sv, { "ft²"sv, UnitCategory::Area, 0.09290304 } },
    { "in²"sv, { "in²"sv, UnitCategory::Area, 0.00064516 } },
    { "mi²"sv, { "mi²"sv, UnitCategory::Area, 2589988.110336 } },
    // Data, in bytes.
    { "bit"sv, { "bit"sv, UnitCategory::Data, 0.125 } },
    { "b"sv, { "B"sv, UnitCategory::Data, 1 } },
    { "byte"sv, { "B"sv, UnitCategory::Data, 1 } },
    { "bytes"sv, { "B"sv, UnitCategory::Data, 1 } },
    { "kb"sv, { "kB"sv, UnitCategory::Data, 1e3 } },
    { "mb"sv, { "MB"sv, UnitCategory::Data, 1e6 } },
    { "gb"sv, { "GB"sv, UnitCategory::Data, 1e9 } },
    { "tb"sv, { "TB"sv, UnitCategory::Data, 1e12 } },
    { "pb"sv, { "PB"sv, UnitCategory::Data, 1e15 } },
    { "kib"sv, { "KiB"sv, UnitCategory::Data, 1024.0 } },
    { "mib"sv, { "MiB"sv, UnitCategory::Data, 1024.0 * 1024 } },
    { "gib"sv, { "GiB"sv, UnitCategory::Data, 1024.0 * 1024 * 1024 } },
    { "tib"sv, { "TiB"sv, UnitCategory::Data, 1024.0 * 1024 * 1024 * 1024 } },
    // Time, in seconds.
    { "ms"sv, { "ms"sv, UnitCategory::Time, 1e-3 } },
    { "s"sv, { "s"sv, UnitCategory::Time, 1 } },
    { "sek"sv, { "s"sv, UnitCategory::Time, 1 } },
    { "sekunde"sv, { "s"sv, UnitCategory::Time, 1 } },
    { "sekunden"sv, { "s"sv, UnitCategory::Time, 1 } },
    { "min"sv, { "min"sv, UnitCategory::Time, 60 } },
    { "minute"sv, { "min"sv, UnitCategory::Time, 60 } },
    { "minuten"sv, { "min"sv, UnitCategory::Time, 60 } },
    { "h"sv, { "h"sv, UnitCategory::Time, 3600 } },
    { "std"sv, { "h"sv, UnitCategory::Time, 3600 } },
    { "stunde"sv, { "h"sv, UnitCategory::Time, 3600 } },
    { "stunden"sv, { "h"sv, UnitCategory::Time, 3600 } },
    { "d"sv, { "Tage"sv, UnitCategory::Time, 86400 } },
    { "tag"sv, { "Tage"sv, UnitCategory::Time, 86400 } },
    { "tage"sv, { "Tage"sv, UnitCategory::Time, 86400 } },
    { "tagen"sv, { "Tage"sv, UnitCategory::Time, 86400 } },
    { "woche"sv, { "Wochen"sv, UnitCategory::Time, 604800 } },
    { "wochen"sv, { "Wochen"sv, UnitCategory::Time, 604800 } },
    { "monat"sv, { "Monate"sv, UnitCategory::Time, 2629746 } },
    { "monate"sv, { "Monate"sv, UnitCategory::Time, 2629746 } },
    { "jahr"sv, { "Jahre"sv, UnitCategory::Time, 31556952 } },
    { "jahre"sv, { "Jahre"sv, UnitCategory::Time, 31556952 } },
    // Energy, in joules.
    { "j"sv, { "J"sv, UnitCategory::Energy, 1 } },
    { "joule"sv, { "J"sv, UnitCategory::Energy, 1 } },
    { "kj"sv, { "kJ"sv, UnitCategory::Energy, 1e3 } },
    { "cal"sv, { "cal"sv, UnitCategory::Energy, 4.184 } },
    { "kcal"sv, { "kcal"sv, UnitCategory::Energy, 4184 } },
    { "wh"sv, { "Wh"sv, UnitCategory::Energy, 3600 } },
    { "kwh"sv, { "kWh"sv, UnitCategory::Energy, 3.6e6 } },
    // Pressure, in pascals.
    { "pa"sv, { "Pa"sv, UnitCategory::Pressure, 1 } },
    { "hpa"sv, { "hPa"sv, UnitCategory::Pressure, 100 } },
    { "kpa"sv, { "kPa"sv, UnitCategory::Pressure, 1000 } },
    { "bar"sv, { "bar"sv, UnitCategory::Pressure, 1e5 } },
    { "mbar"sv, { "mbar"sv, UnitCategory::Pressure, 100 } },
    { "psi"sv, { "psi"sv, UnitCategory::Pressure, 6894.757293168 } },
    { "atm"sv, { "atm"sv, UnitCategory::Pressure, 101325 } },
    { "mmhg"sv, { "mmHg"sv, UnitCategory::Pressure, 133.322387415 } },
    // Power, in watts.
    { "w"sv, { "W"sv, UnitCategory::Power, 1 } },
    { "watt"sv, { "W"sv, UnitCategory::Power, 1 } },
    { "kw"sv, { "kW"sv, UnitCategory::Power, 1e3 } },
    { "ps"sv, { "PS"sv, UnitCategory::Power, 735.49875 } },
    { "hp"sv, { "hp"sv, UnitCategory::Power, 745.69987158227 } },
};

Optional<Unit> unit_named(StringView name)
{
    for (auto const& entry : unit_names) {
        if (entry.name == name)
            return entry.unit;
    }
    return {};
}

String lowercase(StringView text)
{
    StringBuilder builder;
    for (auto code_point : Utf8View { text })
        builder.append_code_point(code_point < 128 ? to_ascii_lowercase(code_point) : (code_point == 0xC4 ? 0xE4 : code_point == 0xD6 ? 0xF6 : code_point == 0xDC ? 0xFC : code_point));
    return MUST(builder.to_string());
}

String trimmed_and_collapsed(StringView text)
{
    StringBuilder builder;
    bool last_was_space = true;
    for (auto code_point : Utf8View { text }) {
        if (is_ascii_space(code_point) || code_point == 0xA0 || code_point == 0x202F) {
            if (!last_was_space)
                builder.append(' ');
            last_was_space = true;
            continue;
        }
        builder.append_code_point(code_point);
        last_was_space = false;
    }
    auto result = builder.to_byte_string();
    if (result.ends_with(' '))
        result = result.substring(0, result.length() - 1);
    return MUST(String::from_byte_string(result));
}

// The amount before a unit: a number or a calculation, or nothing for one.
Optional<double> amount(StringView text)
{
    if (text.trim_whitespace().is_empty())
        return 1.0;
    auto tokens = tokenize(text);
    if (!tokens.has_value() || tokens->is_empty())
        return {};
    Parser parser { *tokens };
    return parser.parse();
}

// Splits "10 km" into the amount and the unit: the longest unit name that ends the text, after a number or space.
Optional<Unit> split_amount_and_unit(StringView text, double& value)
{
    auto trimmed = text.trim_whitespace();
    Optional<Unit> best;
    size_t best_length = 0;
    for (auto const& entry : unit_names) {
        if (entry.name.length() <= best_length || !trimmed.ends_with(entry.name))
            continue;
        auto before = trimmed.substring_view(0, trimmed.length() - entry.name.length());
        // NB: The unit is a word of its own, not the end of one ("10 km" or "10km", but not "10 akm").
        if (!before.is_empty() && is_ascii_alpha(before[before.length() - 1]))
            continue;
        auto number = amount(before);
        if (!number.has_value())
            continue;
        best = entry.unit;
        best_length = entry.name.length();
        value = *number;
    }
    return best;
}

bool is_date_like(StringView text)
{
    // 2026-12-06 or 06-12-2026: dates, not subtractions.
    auto parts = text.split_view('-');
    if (parts.size() != 3)
        return false;
    for (auto part : parts) {
        if (part.is_empty() || part.length() > 4 || !all_of(part, is_ascii_digit))
            return false;
    }
    return true;
}

bool looks_like_phone_number(StringView text)
{
    // "0800-123456" or "+49 30 123456": only digits, spaces, dashes and a leading plus.
    if (!text.starts_with('0') && !text.starts_with('+'))
        return false;
    return all_of(text, [](char c) { return is_ascii_digit(c) || c == ' ' || c == '-' || c == '+' || c == '/'; });
}

String superscript(int exponent)
{
    static constexpr StringView digits[] = { "⁰"sv, "¹"sv, "²"sv, "³"sv, "⁴"sv, "⁵"sv, "⁶"sv, "⁷"sv, "⁸"sv, "⁹"sv };
    StringBuilder builder;
    if (exponent < 0)
        builder.append("⁻"sv);
    auto text = ByteString::number(exponent < 0 ? -exponent : exponent);
    for (auto c : text)
        builder.append(digits[c - '0']);
    return MUST(builder.to_string());
}

String with_german_separators(ByteString const& plain, bool group_thousands)
{
    // plain is "-1234.5678"
    StringBuilder builder;
    auto text = plain.view();
    if (text.starts_with('-')) {
        builder.append("−"sv);
        text = text.substring_view(1);
    }
    auto point = text.find('.');
    auto integer_part = point.has_value() ? text.substring_view(0, *point) : text;
    auto fraction_part = point.has_value() ? text.substring_view(*point + 1) : StringView {};
    for (size_t i = 0; i < integer_part.length(); ++i) {
        if (group_thousands && i > 0 && (integer_part.length() - i) % 3 == 0)
            builder.append('.');
        builder.append(integer_part[i]);
    }
    if (!fraction_part.is_empty()) {
        builder.append(',');
        builder.append(fraction_part);
    }
    return MUST(builder.to_string());
}

ByteString plain_number(double value, int significant_digits)
{
    if (value == 0)
        return "0";
    auto magnitude = static_cast<int>(floor(log10(fabs(value))));
    auto decimals = clamp(significant_digits - 1 - magnitude, 0, 12);
    // NB: Not printf, which writes the decimal separator of the process's locale, a comma in a German desktop session.
    auto scaled = llroundl(static_cast<long double>(fabs(value)) * powl(10.0L, decimals));
    auto digits = ByteString::number(static_cast<u64>(scaled));
    if (decimals > 0) {
        if (digits.length() <= static_cast<size_t>(decimals))
            digits = ByteString::formatted("{}{}", ByteString::repeated('0', decimals + 1 - digits.length()), digits);
        digits = ByteString::formatted("{}.{}", digits.substring_view(0, digits.length() - decimals), digits.substring_view(digits.length() - decimals));
    }
    ByteString text = value < 0 ? ByteString::formatted("-{}", digits) : digits;
    if (text.contains('.')) {
        while (text.ends_with('0'))
            text = text.substring(0, text.length() - 1);
        if (text.ends_with('.'))
            text = text.substring(0, text.length() - 1);
    }
    if (text == "-0")
        return "0";
    return text;
}

String format_number(double value, bool group_thousands)
{
    if (value == 0 || fabs(value) < 1e-300)
        return "0"_string;
    auto magnitude = fabs(value);
    if (magnitude >= 1e15 || magnitude < 1e-6) {
        auto exponent = static_cast<int>(floor(log10(magnitude)));
        auto mantissa = value / pow(10.0, exponent);
        // NB: Rounding the mantissa can carry it to 10.
        if (fabs(mantissa) >= 9.999995) {
            mantissa /= 10;
            ++exponent;
        }
        return MUST(String::formatted("{} · 10{}", with_german_separators(plain_number(mantissa, 6), false), superscript(exponent)));
    }
    return with_german_separators(plain_number(value, 10), group_thousands);
}

}

String format_omnibox_number(double value)
{
    return format_number(value, true);
}

static Optional<OmniboxAnswer> convert_units(StringView left, StringView right)
{
    double value = 0;
    auto from = split_amount_and_unit(left, value);
    auto to = unit_named(right.trim_whitespace());
    if (!from.has_value() || !to.has_value() || from->category != to->category)
        return {};
    double result = 0;
    if (from->category == UnitCategory::Temperature) {
        auto kelvin = value * from->factor + from->offset;
        if (kelvin < 0)
            return {};
        result = (kelvin - to->offset) / to->factor;
    } else {
        result = value * from->factor / to->factor;
    }
    if (!isfinite(result))
        return {};
    return OmniboxAnswer {
        .kind = OmniboxAnswer::Kind::UnitConversion,
        .question = MUST(String::formatted("{} {} in {}", format_number(value, true), from->symbol, to->symbol)),
        .result = MUST(String::formatted("{} {}", format_number(result, true), to->symbol)),
        .value = format_number(result, false),
    };
}

static Optional<OmniboxAnswer> unit_conversion(String const& text)
{
    static constexpr StringView connectors[] = { " in "sv, " to "sv, " nach "sv, " zu "sv, " als "sv, " = "sv, " -> "sv, " → "sv };
    auto whole = text.bytes_as_string_view();
    for (auto connector : connectors) {
        // NB: "in" is also the inch, as in "10 in in cm", so every place of the connector is tried.
        for (size_t start = 0; start < whole.length();) {
            auto found = whole.substring_view(start).find(connector);
            if (!found.has_value())
                break;
            auto index = start + *found;
            start = index + 1;
            if (auto answer = convert_units(whole.substring_view(0, index), whole.substring_view(index + connector.length())); answer.has_value())
                return answer;
        }
    }
    return {};
}

Optional<OmniboxAnswer> omnibox_answer_for(StringView input)
{
    auto trimmed = input.trim_whitespace();
    if (trimmed.is_empty() || trimmed.length() > maximum_input_length || !Utf8View { trimmed }.validate())
        return {};
    // A leading "=" asks for a calculation however the text looks.
    bool asked_for_answer = trimmed.starts_with('=');
    if (asked_for_answer)
        trimmed = trimmed.substring_view(1).trim_whitespace();
    if (trimmed.is_empty())
        return {};
    // NB: Addresses and searches with a scheme or path are no calculations.
    if (trimmed.contains("://"sv) || trimmed.contains("www."sv))
        return {};
    if (!asked_for_answer && (is_date_like(trimmed) || looks_like_phone_number(trimmed)))
        return {};

    auto text = trimmed_and_collapsed(lowercase(trimmed));
    if (auto conversion = unit_conversion(text); conversion.has_value())
        return conversion;

    auto tokens = tokenize(text);
    if (!tokens.has_value() || tokens->is_empty())
        return {};
    Parser parser { *tokens };
    auto result = parser.parse();
    if (!result.has_value() || !parser.did_calculate())
        return {};

    return OmniboxAnswer {
        .kind = OmniboxAnswer::Kind::Calculation,
        .question = MUST(String::from_utf8(trimmed)),
        .result = format_number(*result, true),
        .value = format_number(*result, false),
    };
}

}
