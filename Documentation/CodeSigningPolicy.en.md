[![Deutsch](badges/deutsch.svg)](CodeSigningPolicy.md)

# Code signing policy

Free code signing provided by [SignPath.io](https://about.signpath.io/), certificate by [SignPath Foundation](https://signpath.org/).

The Windows installer of Dumango Browser and the project's own programs in it (`DumangoBrowser.exe`, `ladybird.exe`,
the helper processes and `Deinstallieren.exe`) are signed through the SignPath Foundation. Windows then shows
"SignPath Foundation" as the publisher. Libraries of other projects (Qt, the libraries from vcpkg, the compiler
runtime) are not signed with this certificate; they keep the signature of their makers or stay unsigned.

## How a signed release is made

- The source code is public at [git.dumango.com/msdong/Dumango_Browser](https://git.dumango.com/msdong/Dumango_Browser),
  mirrored to [GitHub](https://github.com/msdong/Dumango-Browser) and [Codeberg](https://codeberg.org/msdong/Dumango_Browser).
- It is built only on GitHub Actions' Windows runners by the workflow
  [`.github/workflows/windows-build.yml`](../.github/workflows/windows-build.yml) from the `master` branch.
  For every request SignPath verifies that the files come from exactly that build and that commit.
- Which files are signed, and with which product name and version, is defined in
  [`.signpath/artifact-configurations`](../.signpath/artifact-configurations).
- Every signing request is approved manually before anything is signed.

## Roles

- Committers and reviewers: [msdong](https://github.com/msdong)
- Approvers: [msdong](https://github.com/msdong)

Contributions from others (pull requests) are reviewed before they are merged. All accounts that may change code or
approve signing requests use multi-factor authentication.

## Privacy policy

This program will not transfer any information to other networked systems unless specifically requested by the user
or the person installing or operating it. The only connections the browser makes on its own are:

- the update check (signed release list from git.dumango.com, Codeberg as fallback),
- downloading the filter and protection lists (ad and tracker blocking, protection from dangerous sites) from their
  providers.

The installer shows these connections on its "Datenschutz" (privacy) page and lets you turn them off; in the browser
they can be changed at any time under Einstellungen → Datenschutz und Sicherheit → Automatische Verbindungen
(Settings → Privacy and security → Automatic connections; the browser's interface is German). Websites you visit
yourself are covered by their own privacy policies.

## Uninstalling

The browser can be removed completely through Windows Settings → Apps or with `Deinstallieren.exe` in its program
folder. Your profile (bookmarks, passwords, history) is kept.

## Reporting problems or abuse

Please report bugs as an [issue](https://codeberg.org/msdong/Dumango_Browser/issues). If you believe a file signed with
this certificate violates the SignPath Foundation's rules, report it to SignPath as described in the
[SignPath Foundation conditions](https://signpath.org/terms).
