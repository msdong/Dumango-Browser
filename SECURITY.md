# Sicherheitsrichtlinie

## Sicherheitslücke melden

Bitte melde Sicherheitslücken in Dumango Browser **nicht öffentlich** mit Details, weder in Issues noch in Pull
Requests. Eine Lücke, die vor ihrer Behebung bekannt wird, gefährdet alle, die Dumango Browser nutzen.

So gehst du vor:

1. Öffne im [Issue-Tracker auf Codeberg](https://codeberg.org/msdong/Dumango_Browser/issues/new) ein Issue mit dem Titel
   **„Sicherheitsproblem – bitte Kontakt aufnehmen“**, ohne technische Details.
2. Der Maintainer meldet sich dort und vereinbart mit dir einen vertraulichen Weg für die Details.

Ein hilfreicher Bericht nennt die getestete Version oder den Commit, deine Plattform und enthält einen minimalen
Testfall, der das Problem nachstellt. Hast du die Lücke mit einem Fuzzer gefunden, lege bitte die auslösende Eingabe
und den verwendeten Build bei. Prüfe bitte vorher, ob das Problem mit dem aktuellen Stand des `master`-Branches noch
auftritt.

Betrifft die Lücke auch das Original, melde sie zusätzlich vertraulich an
[Ladybird](https://github.com/LadybirdBrowser/ladybird/security).

## Unterstützte Versionen

Sicherheitskorrekturen gehen in den `master`-Branch und in das nächste Release. Unterstützt wird immer das neueste
Release für Linux (Fedora RPM, Ubuntu/Debian DEB) und Windows; das eingebaute Update installiert es mit einem Klick.
Ältere Releases erhalten keine eigenen Korrekturen.

## Was nach der Meldung passiert

Der Maintainer bestätigt den Eingang innerhalb von 3 Werktagen und gibt nach der ersten Prüfung innerhalb von
7 Tagen eine Einschätzung des Schweregrads. Angestrebte Fristen bis zum Release mit der Korrektur:

| Schweregrad | Beispiel | Ziel |
|---|---|---|
| Kritisch | Codeausführung außerhalb der Sandbox allein durch eine Webseite | 7 Tage |
| Hoch | Speicherfehler im Renderer, Umgehung der Same-Origin-Policy oder der Site-Isolation | 14 Tage |
| Mittel | Fälschung der Adressleiste, Umgehung von CSP oder Werbeblocker-Schutz | 30 Tage |
| Niedrig | Nur aus einem schon kompromittierten Prozess ausnutzbar, Informationslecks ohne Schaden | nächstes Release |

Es gilt **koordinierte Veröffentlichung**: Details werden erst veröffentlicht, wenn ein Release mit der Korrektur
verfügbar ist, spätestens aber nach **90 Tagen**, wie bei den meisten Browser-Herstellern üblich. Wird eine Lücke
schon ausgenutzt, kann die Frist im Einvernehmen auf 7 Tage verkürzt werden; sie kann im Einvernehmen auch verlängert
werden. Ist auch Ladybird oder ein anderes Projekt betroffen, gilt die längste vereinbarte Frist.

Nach der Behebung wird das Problem im [CHANGELOG](CHANGELOG.md) beschrieben; wer die Lücke vertraulich gemeldet hat,
wird auf Wunsch dort genannt. Berichte, die keine Sicherheitsprobleme sind, werden als normale Issues weitergeführt.
Eine Bug-Bounty mit Geldprämien gibt es nicht, da Dumango Browser ein privates Projekt ohne Einnahmen ist.

## Wie Dumango Browser Lücken vorbeugt

- Webseiten laufen in abgeschotteten Prozessen je Website (Site-Isolation); unter Linux mit seccomp-Filtern und
  Namespaces, unter Windows mit eingeschränktem Token, niedriger Integrität, AppContainer und Job-Objekten. Jeder
  Hilfsprozess prüft beim Start, ob er wirklich abgeschottet ist, und läuft sonst nicht.
- Releases sind signiert; das Update prüft die Signatur der Versionsliste und die SHA-256 des Pakets.
- Passwörter, Passkeys und Zugangsdaten liegen nur verschlüsselt im Profil.
- Jede Änderung durchläuft vor einem Release die Testsammlungen (darunter Web-Platform-Tests und test262) und eine
  Sicherheitsprüfung des Release-Pakets.

## Umfang

Zum Beispiel im Umfang:

- Speicherfehler (use-after-free, Lese- und Schreibzugriffe außerhalb der Grenzen, Typverwechslung), die Webinhalte in
  einem beliebigen Prozess auslösen können
- Ausbrüche aus der Sandbox des WebContent-Prozesses oder eines anderen Hilfsprozesses
- Umgehungen der Same-Origin-Policy, der Site-Isolation, der Content Security Policy oder der iframe-Sandbox
- Fälschung der Adressleiste oder anderer Teile der Browser-Oberfläche
- Fehler bei der Prüfung von IPC-Nachrichten, über die ein kompromittierter Hilfsprozess auf die Oberfläche oder andere
  Prozesse einwirken kann

Nicht im Umfang:

- Fehlende Web-Funktionen (statt Fehlern in vorhandenen); sie werden als normale Issues behandelt
- Lücken in Websites selbst, etwa Cross-Site-Scripting auf einer bestimmten Seite
- Kontrollierte Abstürze des abgeschotteten WebContent-Prozesses ohne Speicherbeschädigung (fehlgeschlagene Prüfung,
  Nullzeiger, Stacküberlauf an der Schutzseite); bitte als normales Issue melden

Fehler in eingebundenen Bibliotheken (Bild- und Videodekodierung, Internationalisierung, 2D-Grafik, Netzwerk, TLS)
gehören zu deren Maintainern. Betrifft das Problem eher die Einbindung in Dumango Browser, melde es wie oben
beschrieben.

## Bekannte Einschränkungen

Die Prozess-Isolation wird noch gehärtet: Der Browser-Prozess und die übrigen Hilfsprozesse behandeln noch nicht jede
Anfrage des WebContent-Prozesses als nicht vertrauenswürdig. Eine Lücke, die nur aus einem bereits kompromittierten
WebContent-Prozess heraus ausnutzbar ist, gilt deshalb als weniger schwer. Bitte melde sie trotzdem vertraulich.

## English summary

Please report security issues in Dumango Browser privately: open an issue on
[Codeberg](https://codeberg.org/msdong/Dumango_Browser/issues/new) titled "Security issue – please get in touch" without
technical details, and the maintainer will arrange a confidential channel. Receipt is confirmed within 3 working days.
Fixes ship in the next release (target: 7 days for critical, 14 days for high severity). Disclosure is coordinated:
details are published once a fixed release is available, at the latest after 90 days. There is no paid bug bounty;
reporters are credited in the changelog if they wish. A machine-readable contact is in [.well-known/security.txt](.well-known/security.txt) (RFC 9116).
