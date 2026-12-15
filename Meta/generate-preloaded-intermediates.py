#!/usr/bin/env python3
"""Writes Base/res/ladybird/Intermediates.der from the CCADB report of the intermediate certificates that lead to roots
Mozilla trusts, the list Firefox preloads intermediates from.

RequestServer only builds chains from these certificates and trusts none of them itself. Only certificates that are
valid now and may issue server certificates are kept. Run it before a release to pick up new intermediates."""

import argparse
import csv
import datetime
import io
import pathlib
import sys
import urllib.request

from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.x509.oid import ExtendedKeyUsageOID

REPORT_URL = "https://ccadb.my.salesforce-sites.com/mozilla/MozillaIntermediateCertsCSVReport"
OUTPUT = pathlib.Path(__file__).resolve().parent.parent / "Base/res/ladybird/Intermediates.der"


def may_issue_server_certificates(certificate):
    try:
        usages = certificate.extensions.get_extension_for_class(x509.ExtendedKeyUsage).value
    except x509.ExtensionNotFound:
        return True
    return ExtendedKeyUsageOID.SERVER_AUTH in usages or ExtendedKeyUsageOID.ANY_EXTENDED_KEY_USAGE in usages


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--report", help="A downloaded copy of the CCADB report instead of fetching it")
    parser.add_argument("--output", default=str(OUTPUT))
    args = parser.parse_args()

    if args.report:
        text = pathlib.Path(args.report).read_text(encoding="utf-8")
    else:
        with urllib.request.urlopen(REPORT_URL, timeout=120) as response:
            text = response.read().decode("utf-8")

    csv.field_size_limit(sys.maxsize)
    now = datetime.datetime.now(datetime.timezone.utc)
    certificates = {}
    for row in csv.DictReader(io.StringIO(text, newline="")):
        try:
            certificate = x509.load_pem_x509_certificate(row["PEM"].strip().encode())
        except ValueError:
            continue
        if not (certificate.not_valid_before_utc <= now < certificate.not_valid_after_utc):
            continue
        if not may_issue_server_certificates(certificate):
            continue
        der = certificate.public_bytes(serialization.Encoding.DER)
        certificates[certificate.fingerprint(hashes.SHA256())] = (certificate.subject.rfc4514_string(), der)

    if len(certificates) < 500:
        sys.exit(f"Only {len(certificates)} certificates in the report, refusing to write a short list")

    ordered = sorted(certificates.items(), key=lambda item: (item[1][0], item[0]))
    pathlib.Path(args.output).write_bytes(b"".join(der for _, (_, der) in ordered))
    print(f"Wrote {len(ordered)} intermediates to {args.output}")


if __name__ == "__main__":
    main()
