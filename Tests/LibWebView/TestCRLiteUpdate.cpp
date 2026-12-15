/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/LexicalPath.h>
#include <LibCRLite/FilterSet.h>
#include <LibCore/File.h>
#include <LibTest/TestCase.h>
#include <LibWebView/CRLiteRecords.h>
#include <LibWebView/ContentSignature.h>

// The cert-revocations collection as Mozilla served it on 2026-12-15, with the chain of the certificate that signed it.
static ByteBuffer read(StringView name)
{
    auto path = LexicalPath::join(CRLITE_TEST_DATA ""sv, name).string();
    return MUST(MUST(Core::File::open(path, Core::File::OpenMode::Read))->read_until_eof());
}

static constexpr auto served_at = UnixDateTime::from_seconds_since_epoch(1797303422);

TEST_CASE(mozillas_signature_of_the_collection_is_accepted)
{
    auto changeset = read("changeset.json"sv);
    auto signature = MUST(WebView::CRLiteRecords::signature_of(changeset));
    EXPECT_EQ(signature.chain_url.starts_with("https://content-signature-2.cdn.mozilla.net/"sv), true);
    auto payload = MUST(CRLite::signed_payload(changeset));
    auto chain = read("chain.pem"sv);
    EXPECT(!WebView::ContentSignature::verify(payload, signature.signature, chain, WebView::ContentSignature::revocation_signer, served_at).is_error());
}

TEST_CASE(a_changed_collection_or_another_signer_is_refused)
{
    auto changeset = read("changeset.json"sv);
    auto signature = MUST(WebView::CRLiteRecords::signature_of(changeset));
    auto chain = read("chain.pem"sv);

    // Another filter hash, as an attacker would put in, breaks the signature.
    auto changed = MUST(ByteBuffer::copy(changeset));
    auto text = StringView { changed };
    auto position = text.find("\"hash\":\""sv);
    VERIFY(position.has_value());
    changed[*position + 8] = changed[*position + 8] == 'a' ? 'b' : 'a';
    auto changed_payload = MUST(CRLite::signed_payload(changed));
    EXPECT(WebView::ContentSignature::verify(changed_payload, signature.signature, chain, WebView::ContentSignature::revocation_signer, served_at).is_error());

    auto payload = MUST(CRLite::signed_payload(changeset));
    EXPECT(WebView::ContentSignature::verify(payload, signature.signature, chain, "remote-settings.content-signature.mozilla.org"sv, served_at).is_error());
    // A chain missing the root is no chain to Mozilla.
    auto text_chain = StringView { chain };
    auto last = text_chain.find_last("-----BEGIN CERTIFICATE-----"sv);
    VERIFY(last.has_value());
    EXPECT(WebView::ContentSignature::verify(payload, signature.signature, text_chain.substring_view(0, *last).bytes(), WebView::ContentSignature::revocation_signer, served_at).is_error());
}

TEST_CASE(the_newest_full_filter_and_its_deltas_are_chosen)
{
    auto changeset = read("changeset.json"sv);
    auto selection = MUST(WebView::CRLiteRecords::select(changeset));
    EXPECT_EQ(selection.filters.size(), 27u);
    EXPECT_EQ(selection.filters[0].hash, "4a6c75cc377da948ed0aa7917abbcfb597337f1d48afe830b46973035f5fe050"sv);
    EXPECT_EQ(selection.filters[0].size, 7125962u);
    EXPECT_EQ(selection.newest.milliseconds_since_epoch(), 1797293222000);
    EXPECT_EQ(selection.collection_timestamp, 1797303422219u);
}

TEST_CASE(filter_hashes_are_compared_exactly)
{
    auto bytes = "abc"sv.bytes();
    EXPECT(WebView::CRLiteRecords::hash_matches(bytes, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"sv));
    EXPECT(!WebView::CRLiteRecords::hash_matches(bytes, "BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD"sv));
}
