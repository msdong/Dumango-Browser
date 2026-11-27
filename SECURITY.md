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

Sicherheitskorrekturen gehen in den `master`-Branch und in das nächste Release.

## Was nach der Meldung passiert

Der Maintainer prüft jeden Bericht. Nach der Behebung wird das Problem im [CHANGELOG](CHANGELOG.md) beschrieben; wer
die Lücke vertraulich gemeldet hat, wird auf Wunsch genannt. Standardmäßig gilt eine Frist von 30 Tagen bis zur
Veröffentlichung, die im Einvernehmen verlängert werden kann. Ist auch Ladybird oder ein anderes Projekt betroffen,
gilt die längste vereinbarte Frist.

Berichte, die keine Sicherheitsprobleme sind, werden als normale Issues weitergeführt. Eine Bug-Bounty gibt es nicht.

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
