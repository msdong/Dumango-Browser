# Bei Dumango Browser mitmachen

Dumango Browser ist ein unabhängiger Fork von [Ladybird](https://github.com/LadybirdBrowser/ladybird) und wird auf
[git.dumango.com](https://git.dumango.com/msdong/Dumango_Browser) entwickelt und nach [Codeberg](https://codeberg.org/msdong/Dumango_Browser) gespiegelt. Fehlerberichte, Testfälle, Rückmeldungen zur
Oberfläche und Pull Requests sind willkommen.

Wie der Browser aufgebaut ist, beschreibt die [Dokumentation](Documentation/README.md); wie du ihn baust, steht im
[README](README.md#bauen-und-installieren).

## Fehler melden

- Ein Issue pro Fehler. Mehrere Themen in einem Issue erschweren Diskussion und Abschluss.
- Am einfachsten über **Fehler melden** im Feedback-Menü des Browsers: Es öffnet ein vorausgefülltes Issue mit allen
  technischen Angaben, die du vor dem Absenden prüfst.
- Halte dich an die [Hinweise zum Melden von Fehlern](ISSUES.md), besonders an den reduzierten Testfall.
- Sicherheitslücken bitte nie öffentlich melden, sondern wie in der [Sicherheitsrichtlinie](SECURITY.md) beschrieben.
- Kommentiere Issues nur mit Inhalten, die zur Lösung beitragen.

Betrifft ein Fehler auch das Original, hilft eine zusätzliche Meldung bei Ladybird allen.

## Code beitragen

- Pull Requests gehen auf Codeberg gegen den Branch `master`, weil sich dort jeder ein Konto anlegen kann.
- Halte dich an den [Code-Stil](Documentation/CodingStyle.md) und an die [Code-Richtlinien](Documentation/CodePolicy.md).
  `Meta/lint-ci.sh` prüft das vor dem Einreichen.
- Füge für Fehlerbehebungen und neue Funktionen Tests hinzu und lass die betroffenen Tests laufen
  (`./Meta/ladybird.py test`).
- Beschreibe nutzerrelevante Änderungen im [CHANGELOG](CHANGELOG.md).
- Committe keine privaten Daten wie lokale Pfade, IP-Adressen, Zugangsdaten oder Schlüssel.

## Sprache

Die Oberfläche ist deutsch. Texte für Nutzer sind klar, freundlich und knapp; Code, Kommentare und das CHANGELOG sind
wie bei Ladybird auf Englisch.

## Verhaltenskodex

Es gilt der [Verhaltenskodex](CODE_OF_CONDUCT.md). Diskussionen bleiben sachlich und beim Thema Browser-Entwicklung.
