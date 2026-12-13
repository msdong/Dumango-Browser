[![English](badges/english.svg)](CodeSigningPolicy.en.md)

# Code signing policy

Free code signing provided by [SignPath.io](https://about.signpath.io/), certificate by [SignPath Foundation](https://signpath.org/).

Der Windows-Installer von Dumango Browser und die eigenen Programme darin (`DumangoBrowser.exe`, `ladybird.exe`, die
Hilfsprozesse und `Deinstallieren.exe`) werden über die SignPath Foundation signiert. Als Herausgeber zeigt Windows
dann „SignPath Foundation“. Bibliotheken anderer Projekte (Qt, die Bibliotheken aus vcpkg, die Laufzeit des Compilers)
werden nicht mit diesem Zertifikat signiert; sie behalten die Signatur ihrer Hersteller oder bleiben unsigniert.

## Wie ein signiertes Release entsteht

- Der Quellcode liegt öffentlich in [git.dumango.com/msdong/Dumango_Browser](https://git.dumango.com/msdong/Dumango_Browser),
  gespiegelt nach [GitHub](https://github.com/msdong/Dumango-Browser) und [Codeberg](https://codeberg.org/msdong/Dumango_Browser).
- Gebaut wird ausschließlich auf den Windows-Runnern von GitHub Actions mit dem Workflow
  [`.github/workflows/windows-build.yml`](../.github/workflows/windows-build.yml) aus dem Zweig `master`.
  SignPath prüft für jede Anfrage, dass die Dateien aus genau diesem Build und diesem Commit stammen.
- Welche Dateien signiert werden und mit welchem Produktnamen und welcher Version, steht in
  [`.signpath/artifact-configurations`](../.signpath/artifact-configurations).
- Jede Signieranfrage wird von Hand freigegeben. Erst dann wird signiert.

## Rollen

- Autoren (Committer) und Prüfer (Reviewer): [msdong](https://github.com/msdong)
- Freigabe der Signieranfragen (Approver): [msdong](https://github.com/msdong)

Beiträge von anderen (Pull Requests) werden vor der Übernahme geprüft. Alle Konten, die Code ändern oder Signieranfragen
freigeben dürfen, sind mit Zwei-Faktor-Authentifizierung geschützt.

## Datenschutz

Dumango Browser überträgt keine Daten an andere Systeme, außer der Benutzer oder die Person, die ihn installiert oder
betreibt, verlangt es ausdrücklich. Die einzigen Verbindungen, die der Browser von sich aus aufbaut, sind:

- die Prüfung auf Updates (signierte Versionsliste von git.dumango.com, ersatzweise Codeberg),
- das Laden der Filter- und Schutzlisten (Werbe- und Trackerblocker, Schutz vor gefährlichen Seiten) von ihren Anbietern.

Der Installer zeigt diese Verbindungen auf der Seite „Datenschutz“ und lässt sie ausschalten; im Browser lassen sie sich
jederzeit unter Einstellungen → Datenschutz und Sicherheit → Automatische Verbindungen ändern. Für Websites, die du
selbst aufrufst, gelten deren eigene Datenschutzerklärungen.

## Deinstallieren

Der Browser lässt sich unter Windows über Einstellungen → Apps oder mit `Deinstallieren.exe` im Programmordner
vollständig entfernen. Dein Profil (Lesezeichen, Passwörter, Verlauf) bleibt dabei erhalten.

## Fehler oder Missbrauch melden

Fehler bitte als [Issue](https://codeberg.org/msdong/Dumango_Browser/issues) melden. Wer glaubt, dass eine mit diesem
Zertifikat signierte Datei gegen die Regeln der SignPath Foundation verstößt, kann das SignPath melden, wie in den
[Bedingungen der SignPath Foundation](https://signpath.org/terms) beschrieben.
