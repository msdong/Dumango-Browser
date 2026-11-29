/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/StringBuilder.h>
#include <LibURL/Parser.h>
#include <LibWeb/Loader/TrackingParameters.h>

namespace Web {

// Parameters that identify a click, a mailing or an ad campaign, and say nothing about what the page shows.
static constexpr StringView tracking_parameters[] = {
    "fbclid"sv, "gclid"sv, "gclsrc"sv, "dclid"sv, "gbraid"sv, "wbraid"sv, "msclkid"sv, "yclid"sv, "twclid"sv,
    "ttclid"sv, "igshid"sv, "li_fat_id"sv, "mc_cid"sv, "mc_eid"sv, "_hsenc"sv, "_hsmi"sv, "__hssc"sv, "__hstc"sv,
    "__hsfp"sv, "hsCtaTracking"sv, "mkt_tok"sv, "oly_anon_id"sv, "oly_enc_id"sv, "vero_id"sv, "vero_conv"sv,
    "wickedid"sv, "rb_clickid"sv, "s_cid"sv, "ss_email_id"sv, "_openstat"sv, "__s"sv, "srsltid"sv,
};

// Parameter names that start like this belong to campaign tracking as well.
static constexpr StringView tracking_parameter_prefixes[] = {
    "utm_"sv,
    "pk_"sv,
};

static bool is_tracking_parameter(StringView name)
{
    for (auto parameter : tracking_parameters) {
        if (name.equals_ignoring_ascii_case(parameter))
            return true;
    }
    for (auto prefix : tracking_parameter_prefixes) {
        if (name.starts_with(prefix, CaseSensitivity::CaseInsensitive))
            return true;
    }
    return false;
}

struct RedirectLink {
    StringView host;
    StringView path;
    StringView parameter;
};

// Links that only pass through a site to note the click before they go on, and where they go on to.
static constexpr RedirectLink redirect_links[] = {
    { "l.facebook.com"sv, "/l.php"sv, "u"sv },
    { "lm.facebook.com"sv, "/l.php"sv, "u"sv },
    { "l.instagram.com"sv, "/"sv, "u"sv },
    { "l.messenger.com"sv, "/l.php"sv, "u"sv },
    { "out.reddit.com"sv, ""sv, "url"sv },
    { "www.youtube.com"sv, "/redirect"sv, "q"sv },
    { "steamcommunity.com"sv, "/linkfilter/"sv, "url"sv },
    { "slack-redir.net"sv, "/link"sv, "url"sv },
    { "www.google.com"sv, "/url"sv, "q"sv },
    { "www.google.de"sv, "/url"sv, "q"sv },
    { "www.google.at"sv, "/url"sv, "q"sv },
    { "www.google.ch"sv, "/url"sv, "q"sv },
};

static Optional<StringView> query_parameter(StringView query, StringView name)
{
    Optional<StringView> value;
    query.for_each_split_view('&', SplitBehavior::Nothing, [&](StringView pair) {
        if (value.has_value())
            return;
        auto equals = pair.find('=');
        if (equals.has_value() && pair.substring_view(0, *equals) == name)
            value = pair.substring_view(*equals + 1);
    });
    return value;
}

static Optional<URL::URL> destination_of_redirect_link(URL::URL const& url)
{
    if (!url.host().has_value() || !url.query().has_value())
        return {};
    auto host = url.serialized_host();
    auto path = url.serialize_path();
    for (auto const& link : redirect_links) {
        if (!host.equals_ignoring_ascii_case(link.host))
            continue;
        if (!link.path.is_empty() && path != link.path)
            continue;
        auto value = query_parameter(*url.query(), link.parameter);
        if (!value.has_value())
            return {};
        // NB: Form encoding writes a space as a plus.
        auto decoded = URL::percent_decode(value->replace("+"sv, " "sv, ReplaceMode::All));
        auto destination = URL::Parser::basic_parse(decoded);
        // NB: Only a page on the web is a destination, so a link cannot lead anywhere else this way.
        if (!destination.has_value() || !destination->scheme().is_one_of("http"sv, "https"sv))
            return {};
        return destination;
    }
    return {};
}

static bool s_tracking_protection_enabled = false;

void set_tracking_protection_enabled(bool enabled)
{
    s_tracking_protection_enabled = enabled;
}

bool tracking_protection_enabled()
{
    return s_tracking_protection_enabled;
}

URL::URL url_without_tracking(URL::URL const& original)
{
    if (!original.scheme().is_one_of("http"sv, "https"sv))
        return original;

    auto url = destination_of_redirect_link(original).value_or(original);
    if (!url.query().has_value() || url.query()->is_empty())
        return url;

    StringBuilder kept;
    bool removed_any = false;
    url.query()->for_each_split_view('&', SplitBehavior::Nothing, [&](StringView pair) {
        auto name = pair.substring_view(0, pair.find('=').value_or(pair.length()));
        if (is_tracking_parameter(URL::percent_decode(name))) {
            removed_any = true;
            return;
        }
        if (!kept.is_empty())
            kept.append('&');
        kept.append(pair);
    });
    if (!removed_any)
        return url;
    auto query = kept.to_byte_string();
    if (query.is_empty())
        url.set_query({});
    else
        url.set_query(query.view());
    return url;
}

}
