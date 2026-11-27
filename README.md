<p align="center">
  <img src="Base/res/icons/dumango-logo.svg" alt="Dumango Browser Logo" width="160" height="160">
</p>

<h1 align="center">Dumango Browser</h1>

<p align="center">
  <strong>Ein moderner, vollständig quelloffener Fork des Ladybird-Browsers.</strong><br>
  Unabhängige Web-Engine · Deutsche Oberfläche · Mehr Privatsphäre · Open Source unter BSD-2-Clause
</p>

<p align="center">
  <a href="LICENSE"><img alt="Lizenz: BSD-2-Clause" src="https://img.shields.io/badge/Lizenz-BSD--2--Clause-orange"></a>
  <img alt="Plattform: Linux" src="https://img.shields.io/badge/Plattform-Linux-informational">
  <img alt="Basis: Ladybird" src="https://img.shields.io/badge/Basis-Ladybird-red">
</p>

---

> [!IMPORTANT]
> **Dumango Browser ist ein Fork von [Ladybird](https://github.com/LadybirdBrowser/ladybird).** Er basiert auf dem Quellcode des Ladybird-Projekts, wird aber unabhängig weiterentwickelt und ist kein offizielles Produkt der Ladybird Browser Initiative. Dumango Browser ist vollständig Open Source unter der BSD-2-Clause-Lizenz.

## Was ist Dumango Browser?

Dumango Browser ist ein **moderner Fork von [Ladybird](https://ladybird.org)**, dem wirklich unabhängigen Webbrowser mit eigener, an Webstandards orientierter Engine. Dumango Browser übernimmt die Engine und die Multiprozess-Architektur von Ladybird und ergänzt sie um Funktionen für den Alltag: Leseansicht, Nur-HTTPS-Modus, einen besseren Inhaltsblocker, ein modernes Lesezeichen-Menü und eine vollständig deutsche Oberfläche.

Dumango Browser ist **vollständig Open Source**. Der gesamte Quellcode, alle Ressourcen und das Build-System liegen in diesem Repository, es gibt keine proprietären Bestandteile und keine Telemetrie.

> [!NOTE]
> Wie Ladybird befindet sich auch Dumango Browser in einem frühen Entwicklungsstadium. Rechne mit Fehlern und fehlenden Funktionen.

## Verbesserungen gegenüber Ladybird

### Neue Funktionen

| Funktion | Beschreibung |
| --- | --- |
| 📖 **Leseansicht** | Artikel in ruhiger Typografie, mit Hell-, Sepia- und Dunkelmodus, sieben Schriftgrößen und Lesezeit. Aufruf über das Symbol in der Adressleiste oder <kbd>Strg</kbd>+<kbd>Alt</kbd>+<kbd>R</kbd>. Skripte und Styles der Seite werden nie übernommen. |
| 🔒 **Nur HTTPS verwenden** | Lädt Websites immer verschlüsselt. Fehlt HTTPS, fragt Dumango Browser nach, bevor eine Seite unverschlüsselt geladen wird. |
| 🛡️ **Besserer Inhaltsblocker** | Blockierte Werbe-Einbettungen hinterlassen keine leeren Flächen mehr, ein Zähler in der Adressleiste zeigt blockierte Anfragen, Ausnahmen lassen sich von Hand eintragen. |
| 🍪 **Website-Daten löschen** | Cookies und Website-Speicher einer Website (inklusive Subdomains) mit einem Klick entfernen; Cookies einer Seite werden vorher aufgelistet. |
| 🔖 **Modernes Lesezeichen-Menü** | Durchsuchbare Baumansicht mit Favicons und aufklappbaren Ordnern statt verschachtelter Untermenüs. |
| 🕘 **Zuletzt geschlossen** | Die zehn zuletzt geschlossenen Tabs und Fenster direkt im Verlauf-Menü. |
| 🖥️ **Zertifikate im Heimnetz** | Gültige Zertifikate, die auf einen anderen Namen lauten (etwa ein NAS über seine lokale IP), lassen sich gezielt und nur bis zum Beenden vertrauen. |
| 🇩🇪 **Deutsche Oberfläche** | Menüs, Dialoge, Einstellungen und alle internen Seiten auf Deutsch. |
| 🐛 **Fehler melden auf Codeberg** | Das Feedback-Menü öffnet ein vorausgefülltes Issue in diesem Repository. |
| 🔄 **Eigene Update-Prüfung** | Neue Versionen werden über die Release-Liste dieses Repositorys gefunden. |

### Sicherheit

- **Sandbox-Ausbruch behoben:** Ein per Sandbox ohne Skripte eingebettetes Dokument konnte über einen `javascript:`-Link in einem Popup doch Skript ausführen. Dumango Browser beachtet jetzt die Sandbox des Auslösers.
- **`--disable-sandbox` nur in Entwickler-Builds:** Release-Builds lassen sich nicht mehr ohne Prozess-Sandbox starten.
- Zusätzliche Sandbox-Tests aus der Web Platform Test Suite.

### Fehlerbehebungen

- Statische Position fest positionierter Elemente nach dem Verschieben eines Vorfahren korrigiert.
- `Accept-Encoding` in der üblichen Browser-Reihenfolge, damit keine fehlerhaften Server-Caches greifen.
- `Cache.matchAll()` lehnt Promises korrekt in einer Task ab.
- Lesezeichen-Import und -Export als HTML repariert.
- Schnelleres Schließen von Fenstern mit vielen wiederhergestellten Tabs.

Alle Änderungen im Detail stehen im [CHANGELOG](CHANGELOG.md).

## Architektur

Dumango Browser nutzt die [Multiprozess-Architektur](Documentation/ProcessArchitecture.md) von Ladybird: ein UI-Prozess, abgeschottete WebContent-Prozesse pro Website sowie eigene Prozesse für Netzwerk, Bilddekodierung, Compositing und Medien. Die Kernbibliotheken stammen aus Ladybird bzw. SerenityOS:

- **LibWeb** – Web-Rendering-Engine
- **LibJS** – JavaScript-Engine
- **LibWasm** – WebAssembly
- **LibCrypto / LibTLS** – Kryptografie und TLS
- **LibHTTP** – HTTP/1.1-Client
- **LibGfx** – 2D-Grafik und Bildformate
- **LibUnicode** – Unicode und Lokalisierung
- **LibMedia** – Audio- und Videowiedergabe
- **LibCore** – Event-Loop und Betriebssystem-Abstraktion
- **LibIPC** – Kommunikation zwischen den Prozessen

## Bauen und installieren

Voraussetzungen und Details stehen in der [Build-Anleitung](Documentation/BuildInstructionsLadybird.md).

```bash
git clone https://codeberg.org/msdong/Dumango_Browser.git
cd Dumango_Browser
./Meta/ladybird.py run
```

Ein RPM-Paket für Fedora entsteht so:

```bash
cmake --preset Release
ninja -C Build/release
cd Build/release
cpack -G RPM -B ../packages -D "CPACK_COMPONENTS_ALL=ladybird_Runtime;ladybird_SystemIntegration"
```

Bestehende Ladybird-Profile werden weiterverwendet, da Profilordner und interne Kennungen unverändert bleiben.

## Mitmachen

Fehlerberichte und Verbesserungen sind willkommen:

- **Fehler melden:** [Issues auf Codeberg](https://codeberg.org/msdong/Dumango_Browser/issues)
- **Code beitragen:** Pull Requests auf Codeberg

Fehler, die auch das Original betreffen, gehören zusätzlich zu [Ladybird](https://github.com/LadybirdBrowser/ladybird).

## Lizenz und Herkunft

Dumango Browser ist ein Fork von **Ladybird** und steht wie das Original unter der [BSD-2-Clause-Lizenz](LICENSE). Alle Urheberrechtshinweise der Ladybird- und SerenityOS-Entwickler bleiben erhalten. Ein großer Dank an das Ladybird-Team für die großartige Grundlage.

„Ladybird“ ist ein Name der Ladybird Browser Initiative. Dumango Browser ist ein unabhängiges Projekt und steht in keiner Verbindung zur Ladybird Browser Initiative.
