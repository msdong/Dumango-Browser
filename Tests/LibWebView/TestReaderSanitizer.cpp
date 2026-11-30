/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <LibTest/TestCase.h>
#include <LibWebView/ReaderSanitizer.h>

using WebView::sanitize_reader_html;

TEST_CASE(what_the_reader_writes_stays_as_it_is)
{
    auto html = R"(<h2>Titel</h2><p>Ein <em>kurzer</em> Text mit <a href="https://example.com/a?b=1&amp;c=2">Link</a>.</p><figure><img src="https://example.com/bild.png" alt="Ein &quot;Bild&quot;" loading="lazy"><figcaption>Bild</figcaption></figure><ul><li>Eins</li></ul><pre>a &lt; b</pre><hr><br>)"sv;
    EXPECT_EQ(sanitize_reader_html(html), html);
}

TEST_CASE(scripts_handlers_and_frames_go)
{
    EXPECT_EQ(sanitize_reader_html("<p onclick=\"alert(1)\">Text</p><script>alert(1)</script>"sv), "<p>Text</p>"sv);
    EXPECT_EQ(sanitize_reader_html("<img src=x onerror=alert(1)><iframe src=\"https://evil.example\">x</iframe>Rest"sv), "Rest"sv);
    EXPECT_EQ(sanitize_reader_html("<a href=\"javascript:alert(1)\">Link</a>"sv), "<a>Link</a>"sv);
    EXPECT_EQ(sanitize_reader_html("<a href=\"java&#x73;cript:alert(1)\">Link</a>"sv), "<a>Link</a>"sv);
    EXPECT_EQ(sanitize_reader_html("<img src=\"data:image/svg+xml,<svg onload=alert(1)>\" alt=x>"sv), ""sv);
    EXPECT_EQ(sanitize_reader_html("<style>body{}</style><svg><script>alert(1)</script></svg>Text"sv), "Text"sv);
    EXPECT_EQ(sanitize_reader_html("<div><form action=\"https://evil.example\"><input name=p></form></div>Text"sv), "Text"sv);
    EXPECT_EQ(sanitize_reader_html("<!-- <script>alert(1)</script> -->Text"sv), "Text"sv);
    EXPECT_EQ(sanitize_reader_html("<scriptx>Text</scriptx><SCRIPT>alert(1)</SCRIPT >"sv), "Text"sv);
}

TEST_CASE(attributes_cannot_break_out)
{
    EXPECT_EQ(sanitize_reader_html("<img src='https://example.com/x.png' alt='\"><script>alert(1)</script>'>"sv), "<img src=\"https://example.com/x.png\" alt=\"&quot;&gt;&lt;script&gt;alert(1)&lt;/script&gt;\" loading=\"lazy\">"sv);
    EXPECT_EQ(sanitize_reader_html("a < b > c"sv), "a &lt; b &gt; c"sv);
    EXPECT_EQ(sanitize_reader_html("<p"sv), "<p>"sv);
}
