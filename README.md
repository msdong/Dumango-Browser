<p align="center">
  <a href="https://git.dumango.com/msdong/Dumango_Browser/src/branch/master/README.en.md"><img src="Documentation/badges/english.svg" alt="English" height="32"></a>
</p>

<p align="center">
  <img src="Base/res/icons/dumango-logo.svg" alt="Dumango Browser Logo" width="160" height="160">
</p>

<h1 align="center">Dumango Browser</h1>

<p align="center">
  <strong>Ein moderner, vollständig quelloffener Fork des Ladybird-Browsers.</strong><br>
  Unabhängige Web-Engine · Deutsche Oberfläche · Mehr Privatsphäre · Open Source unter BSD-2-Clause
</p>

<p align="center">
  Lizenz: <a href="LICENSE">BSD-2-Clause</a> · Plattform: Linux · Basis: Ladybird
</p>

---

> [!IMPORTANT]
> **Dumango Browser ist ein Fork von [Ladybird](https://github.com/LadybirdBrowser/ladybird).** Er basiert auf dem Quellcode des Ladybird-Projekts, wird aber unabhängig weiterentwickelt und ist kein offizielles Produkt der Ladybird Browser Initiative. Dumango Browser ist vollständig Open Source unter der BSD-2-Clause-Lizenz.

## Was ist Dumango Browser?

Dumango Browser ist ein **moderner Fork von [Ladybird](https://ladybird.org)**, dem wirklich unabhängigen Webbrowser mit eigener, an Webstandards orientierter Engine. Dumango Browser übernimmt die Engine und die Multiprozess-Architektur von Ladybird und ergänzt sie um Funktionen für den Alltag: Leseansicht, Nur-HTTPS-Modus, einen besseren Inhaltsblocker, ein modernes Lesezeichen-Menü und eine vollständig deutsche Oberfläche.

Dumango Browser ist **vollständig Open Source**. Der gesamte Quellcode, alle Ressourcen und das Build-System liegen in diesem Repository, es gibt keine proprietären Bestandteile und keine Telemetrie.

> [!NOTE]
> Dumango Browser ist im **Beta**-Stadium. Wie Ladybird ist er noch in Entwicklung; rechne mit Fehlern und fehlenden Funktionen.

## Verbesserungen gegenüber Ladybird

### Neue Funktionen

Die Funktionen sind nach Bereichen gruppiert, jeder Bereich hat seine eigene dezente Farbe.

> [!IMPORTANT]
> **Sicherheit und Datenschutz**
>
> - **Banking-Fenster**: Menü → „Banking-Fenster öffnen“ startet ein eigenes, abgeschottetes Profil für Onlinebanking, erkennbar am grünen Fensterrahmen und am grünen Abzeichen „Banking“ in der Adressleiste: nur HTTPS, keine Cookies eingebetteter Drittanbieter, keine Erweiterungen, keine Zertifikatsausnahmen, keine Berechtigungen, keine externen Apps, nur Dokumente wie Kontoauszüge als Download, kein Verlauf und kein Cache, Cookies und Sitzungsdaten nur im Arbeitsspeicher und beim Schließen gelöscht, keine WebSockets ins lokale Netz, kein Fernsteuern, Zugangsdaten nur mit Master-Passwort, jede Website in einem eigenen, abgeschotteten Prozess. Unter Windows genauso, dort startet es auch über den Startmenü-Eintrag „Dumango Browser Banking-Fenster“, hat eine eigene Gruppe in der Taskleiste, und seine Seiten laufen nur in einem Prozess mit vollständiger Sandbox (niedrige Integrität, eingeschränktes Token, Job), sonst gar nicht. Deine Banken bestätigst du genau mit ihrer Adresse („Als Bank speichern“); jede andere Seite wird dort deutlich markiert, und Links zu anderen Websites öffnen sich im normalen Fenster.
> - **Phishing-Schutz bei Weiterleitungen**: Leitet eine Seite auf eine gelistete Phishing-Seite weiter, erscheint die Warnung, bevor deren Inhalt lädt.
> - **Hinweis auf das Banking-Fenster**: Ruft man in einem normalen Tab die Seite einer bekannten Bank, Sparkasse, eines Brokers oder Bezahldienstes oder eine der im Banking-Fenster gespeicherten Banken auf, bietet eine Leiste an, sie im Banking-Fenster zu öffnen. Die Liste ist im Browser enthalten, die Erkennung läuft nur auf dem Gerät, nachgemachte Adressen zählen nicht. Abschaltbar unter Einstellungen → Datenschutz und Sicherheit.
> - **Nur HTTPS verwenden**: Standardmäßig an. Lädt Websites immer verschlüsselt. Fehlt HTTPS, fragt Dumango Browser nach, bevor eine Seite unverschlüsselt geladen wird. Einem nicht passenden Zertifikat lässt sich nur für Geräte im lokalen Netz und Entwicklungsserver vertrauen, nie für öffentliche Websites.
> - **Browser-Seiten und data:-Seiten geschützt**: Websites können die Einstellungen und andere Seiten des Browsers nicht öffnen und keine ganzen Seiten aus `data:`-Adressen in einem Tab zeigen (ein kurzer Hinweis unten im Fenster sagt dann, warum nichts passiert); die Leseansicht wird im Hauptprozess bereinigt und führt keine eingeschleusten Skripte aus. Das Profil ist nur für den eigenen Benutzer lesbar.
> - **Adressleiste ohne Zugangsdaten**: Benutzername und Passwort in einer Adresse (`https://bank.example@andere-seite.example`) zeigt die Adressleiste nicht an, sodass immer der echte Server zu sehen ist.
> - **Sichere Download-Namen**: Unsichtbare und Richtungs-Steuerzeichen (mit denen `rechnung<RLO>fdp.exe` wie `rechnungexe.pdf` aussieht), unter Windows verbotene Zeichen, Gerätenamen wie `CON` sowie Punkte und Leerzeichen am Ende werden aus Dateinamen entfernt oder ersetzt. Unter Windows tragen Downloads die Mark of the Web, damit SmartScreen und die geschützte Ansicht von Office sie prüfen; unter macOS die Quarantäne-Markierung.
> - **Schutz vor Phishing und Schadsoftware**: Bekannte Phishing- und Schadsoftware-Adressen (Phishing.Database, OpenPhish, URLhaus) werden vor dem Laden geblockt, mit einer deutlichen Warnseite. Die Prüfung läuft lokal; optional prüft Google Safe Browsing mit eigenem API-Schlüssel zusätzlich, wobei nur 4-Byte-Hash-Präfixe übertragen werden; der Schlüssel liegt verschlüsselt im Schlüsselbund des Systems, die Einstellungen zeigen ihn nur als „Schlüssel gespeichert“ mit grünem Häkchen, nie im Klartext, und er lässt sich ändern oder entfernen; ein Link in den Einstellungen führt direkt zur Seite, auf der man den kostenlosen Schlüssel erstellt. „Als Phishing melden“ im Website-Menü sperrt eine Seite sofort und kann sie bei Phishing.Database, Netcraft oder Google melden.
> - **Passwortmanager**: Nach dem Anmelden fragt der Browser an der Adressleiste, ob er das Passwort speichern soll, auch bei Seiten, die per Skript anmelden; der Benutzername lässt sich dabei korrigieren. Beim nächsten Besuch füllt er die gespeicherte Anmeldung für genau diese Website selbst aus, aber nur auf HTTPS-Seiten und nur in ein sichtbares Passwortfeld; auf unverschlüsselten Seiten und bei versteckten Feldern wählst du die Anmeldung selbst per Klick ins Feld. Die Passwörter liegen verschlüsselt im Profil, ihr Schlüssel im Schlüsselbund des Systems. Ein optionales Master-Passwort (Argon2id) schützt Passwörter und Passkeys zusätzlich, auch ohne Schlüsselbund; nach 15 Minuten ohne Nutzung und beim Sperren des Bildschirms sperren sie sich wieder. Felder für ein neues Passwort bieten ein sicheres, zufälliges Passwort an. Liegt der Schlüssel nur in einer Datei, warnen die Einstellungen davor, und nach dem ersten gespeicherten Passwort bietet der Browser einmalig ein Master-Passwort an; beim Festlegen zeigt eine Anzeige, wie stark es ist. Unter Einstellungen → Passwörter und Passkeys lassen sich alle Anmeldungen durchsuchen, ansehen, kopieren und löschen; Passwörter, Passkeys, Adressen, Schutz und Sichern stehen dort in eigenen Segmenten. Der Export geht als eigene verschlüsselte Datei, als passwortgeschützte Bitwarden-Datei (auch für Vaultwarden, verschlüsselt) oder als CSV für andere Browser (unverschlüsselt, nur nach deutlicher Warnung); passwortgeschützte Bitwarden-Dateien lassen sich auch importieren. Die Liste der gespeicherten Anmeldungen und Adressen erscheint wie in Chrome und Brave nur, wenn du selbst ins Feld klickst, mit der Tastatur hineinwechselst oder im Feld Pfeil nach unten drückst, nie von selbst beim Laden einer Seite, in Hintergrund-Tabs oder nach dem Neustart; sie hängt am Feld des sichtbaren Tabs, nennt die Website und schließt sich bei Tab- oder Fensterwechsel, beim Scrollen und mit Escape. Die Liste unter dem Feld nimmt die Tastatur nicht weg: Tippen geht weiter ins Feld, Pfeiltasten und Enter wählen aus, Escape schließt sie.
> - **Sicherheitsschlüssel (YubiKey)**: Anmeldungen mit einem USB-Sicherheitsschlüssel wie dem YubiKey funktionieren, etwa bei Google: Der Browser fragt den Schlüssel über libfido2 (CTAP2 und U2F), ein Fenster sagt, dass du ihn einstecken und berühren sollst, und lässt dich abbrechen; hat der Schlüssel eine PIN, fragt der Browser sie immer ab, auf jeder Website, damit niemand nur mit dem Schlüssel allein in deine Konten kommt, auch bei Seiten, die eine Nutzerprüfung verlangen (nach CTAP 2.1: PIN-Schlüssel bekommen die PIN, Schlüssel mit Fingerabdruck prüfen selbst; die Antwort des Schlüssels prüft der Browser, bevor die Seite sie bekommt). Ist noch kein Schlüssel eingesteckt, wartet der Browser bis zu einer Minute darauf. Auch ältere U2F-Registrierungen werden gefunden. Neue Sicherheitsschlüssel lassen sich bei Websites registrieren, im Passkey-Dialog über „Sicherheitsschlüssel verwenden“. Unter Windows fragt der Browser den Schlüssel über das WebAuthn des Systems, mit dem Windows-Dialog für Berührung und PIN (noch ungetestet).
> - **Passkeys**: Websites können mit `navigator.credentials` Passkeys anlegen und sich damit ohne Passwort anmelden. Der Browser fragt vorher nach und zeigt dabei die Herkunft, die er selbst geprüft hat. Verlangt eine Website eine Bestätigung der Identität, fragt das System nach dem Passwort des Benutzerkontos oder dem Fingerabdruck (polkit). Die Passkeys liegen verschlüsselt im Profil, der Schlüssel dazu im Schlüsselbund des Systems (Secret Service unter Linux, DPAPI unter Windows). Unter Einstellungen → Datenschutz lassen sich alle Passkeys ansehen und löschen. Auch die JSON-Schnittstelle von WebAuthn (`parseCreationOptionsFromJSON`, `parseRequestOptionsFromJSON`, `toJSON`) ist da, die etwa der Login von Discord für Passkeys nutzt.
> - **Besserer Inhaltsblocker**: Neben EasyList stehen die Listen von uBlock Origin bereit und sind mit EasyList eingeschaltet. Scriptlets (`##+js(...)`) laufen vor den Skripten der Seite und entschärfen Seiten, die blockierte Werbung erneut einblenden oder Werbeblocker erkennen; AdShield, das blockierte Werbung von ständig wechselnden Domains erneut einblendet, wird auf welt.de, bild.de und weiteren Seiten des Verlags an der Form seiner Adressen erkannt; die vertrauenswürdigen Scriptlets von uBlock Origin (`trusted-...`) dürfen wie dort nur dessen eigene Listen nutzen. `$redirect`-Regeln laden statt blockierter Werbe- und Tracking-Skripte, Bilder, Töne und Videos harmlose Platzhalter, damit Seiten, die darauf warten, weiter funktionieren; prozedurale Filter wie `:has-text()` und `:remove()` blenden aus, was CSS allein nicht erfasst. Mit „Element blockieren…“ im Kontextmenü lässt sich ein Element oder ein Bereich darum dauerhaft ausblenden, auch Werbung in Frames, und ein Werbe-Hintergrundbild entfernen; eine Ebene über der Seite wie ein Cookie-Hinweis wird als Ganzes erkannt und der Bildlauf danach wieder freigegeben. Gleich danach lässt es sich in einer Leiste rückgängig machen, später einzeln oder alle zusammen wieder anzeigen: im Website-Menü („Von dir ausgeblendet“), im Kontextmenü und unter Einstellungen → Inhaltsblockierung → Ausgeblendete Elemente, nach Website sortiert. Blockierte Werbe-Einbettungen hinterlassen keine leeren Flächen mehr, ein Zähler in der Adressleiste zeigt blockierte Anfragen. Das Website-Menü listet pro Tab, was blockiert wurde (Host, Art, Anzahl); einzelne Hosts lassen sich dort für diese Website erlauben und wieder blockieren. Ausnahmen für ganze Websites lassen sich von Hand eintragen. Regeländerungen gestalten nur die Dokumente neu, bei denen sich wirklich etwas ändert.
> - **Einstellungen pro Website**: JavaScript, Cookies sowie Pop-ups und Weiterleitungen lassen sich für jede Website einzeln erlauben oder blockieren (blockierte Pop-ups zeigt ein Symbol in der Adressleiste, das sie für die Seite erlauben kann; der Pop-up-Blocker lässt sich unter Datenschutz auch ganz abschalten), zusätzlich zu Standort, Mikrofon, Kamera, Benachrichtigungen, automatischer Wiedergabe und Dunkelmodus. Benachrichtigungen lassen sich für jede verschlüsselte Website in den Website-Einstellungen (Symbol links in der Adressleiste) erlauben oder blockieren, auch bevor die Seite danach fragt. „Alle Einstellungen“ im Website-Menü zeigt alle Berechtigungen und Inhalte der Website direkt in der Karte, ohne das Einstellungsfenster zu öffnen.
> - **Kamera und Bildschirmfreigabe**: Websites können mit Erlaubnis die Kamera verwenden (`getUserMedia`) und das Bild in einem Video-Element zeigen; der Browser fragt pro Website, merkt sich die Antwort (in privaten Fenstern und auf Bankseiten fragt er jedes Mal neu) und die Erlaubnis lässt sich im Website-Menü und in den Einstellungen wieder entziehen, dann geht die Kamera sofort aus. Solange gefilmt wird, zeigen Tab und Adressleiste ein Kamerasymbol. Eine Website sieht die Kamera nur unter einer eigenen Kennung, nie unter dem Gerätenamen des Systems. Bildschirmfreigabe (`getDisplayMedia`) gibt es nur nach einem Klick in der Seite und jedes Mal mit Rückfrage: unter Wayland wählt man Bildschirm oder Fenster im Dialog des Desktops (Portal, PipeWire), unter X11 und Windows im Dialog des Browsers. Kameras kommen über Qt Multimedia (V4L2 unter Linux, Media Foundation unter Windows); die Seite selbst bekommt nie Zugriff auf das Gerät. In Anrufen (WebRTC, etwa Jitsi) geht das Kamerabild als VP8 hinaus, und Video der anderen kommt als VP8 oder VP9 an (libvpx). Eine USB-Kamera, die man während eines Anrufs ansteckt, erscheint sofort in der Kameraauswahl der Seite (`devicechange`), und wird sie abgezogen, endet ihre Videospur sauber. Unter Einstellungen → Website-Berechtigungen lässt sich eine bevorzugte Kamera wählen, die Websites zuerst angeboten wird. Fehlt eine ausdrücklich verlangte Kamera, meldet der Browser nach Standard einen `OverconstrainedError`, und `getCapabilities()` beschreibt Kamera- und Mikrofonspuren.
> - **Website-Daten verwalten**: Einstellungen → Datenschutz → „Website-Daten verwalten“ zeigt für jede Website, wie viele Cookies und wie viel Speicher sie belegt, mit Suche. Cookies, lokaler Speicher und Cache Storage lassen sich pro Website oder für alle angezeigten löschen, auch direkt aus dem Website-Menü (inklusive Subdomains). Cookies werden über einen Index nach Domain gefunden statt alle durchzugehen. Sitzungscookies enden mit dem Browser, außer er stellt die letzte Sitzung wieder her.
> - **Verbindungssicherheit**: Das Website-Menü zeigt, wie sicher die Verbindung ist, und zeigt die Zertifikatsdetails kompakt direkt im Menü, mit farbigem Status, Restlaufzeit und SHA-256-Fingerabdruck. Unverschlüsselte Geräte im Heimnetz lassen sich dauerhaft als vertrauenswürdig markieren, dann entfällt die Warnung „Nicht sicher“.
> - **Zertifikate im Heimnetz**: Gültige Zertifikate, die auf einen anderen Namen lauten (etwa ein NAS über seine lokale IP), lassen sich gezielt vertrauen – bis zum Beenden oder dauerhaft.
> - **Schutz vor Fingerprinting**: Canvas- und WebGL-Auslesen bekommt wie bei Brave ein unmerkliches Rauschen je Website und Sitzung, Grafikkarte und Prozessorzahl werden nur grob genannt; Global Privacy Control ist standardmäßig an.
> - **Certificate Transparency**: Wie in Chrome muss das Zertifikat einer öffentlichen Website in mindestens zwei bekannten CT-Logs stehen, sonst wird es abgelehnt; heimlich ausgestellte Zertifikate fallen so auf. Lokale Adressen und ausdrücklich vertraute Zertifikate bleiben ausgenommen. Die Log-Liste aktualisiert sich täglich selbst, mit Googles Signatur geprüft; die Einstellungen zeigen ihren Stand.
> - **Entsperrdauer**: Der Entsperrdialog fragt, wie lange die Passwörter entsperrt bleiben (1 Min. bis zum Schließen des Browsers); ein Schloss in der Leiste zeigt die Restzeit und sperrt per Klick. Bildschirmsperre und Standby sperren sofort, das Banking-Fenster fragt jedes Mal neu; die Schlüssel bleiben aus dem Auslagerungsspeicher. Unter Linux lassen sich die Passwörter optional mit Fingerabdruck oder Systemanmeldung entsperren (polkit); fehlt dafür etwas, etwa ein laufender Schlüsselbund, steht der Grund direkt unter dem Schalter. Windows Hello folgt.
> - **Privates Fenster**: Seiten nur über HTTPS (wie mit HTTPS-Only), Cookies, Speicher, IndexedDB, Cache Storage, HSTS-Zusätze und Berechtigungen nur im Arbeitsspeicher, kein Festplatten-Cache, keine Service Worker, kein Verlauf, kein Passwort-Speichern, keine Sitzungswiederherstellung; alles verschwindet mit dem letzten privaten Fenster.
> - **Synchronisierung, Ende-zu-Ende verschlüsselt**: Einstellungen → Synchronisierung gleicht Lesezeichen, Passwörter, Einstellungen und Leseliste zwischen deinen Geräten ab, ohne Konto und ohne Dumango-Server: über einen Ordner (Syncthing, Nextcloud- oder ownCloud-Programm, Netzlaufwerk, USB-Stick) oder einen WebDAV-Server (Nextcloud, ownCloud, NAS, nur per HTTPS). Alles wird vorher auf dem Gerät verschlüsselt (Argon2id und AES-256-GCM), der Ordner oder Server sieht nur verschlüsselte Dateien; das Sync-Passwort wird nirgends gespeichert. Jedes Gerät schreibt nur seine eigene Datei, jeder Eintrag wird einzeln abgeglichen, die neueste Änderung gewinnt. Vor jeder Änderung legt der Browser eine Sicherungskopie im Profil an; „Beenden“ löscht nichts. Läuft unter Linux und Windows.

> [!TIP]
> **Oberfläche und Bedienung**
>
> - **Neuer Tab**: Farbverlauf, große Uhr, Statistiken des Inhaltsblockers sowie eigene Favoriten-Kacheln und das Suchfeld der gewählten Suchmaschine, die wie bei Brave oben auf der Seite stehen; die Favoriten bleiben in einer Reihe und lassen sich mit Pfeilen links und rechts, Mausrad oder Touchpad seitlich durchblättern. Über das Zahnrad lassen sich die Bereiche ein- und ausblenden.
> - **Berechtigungsanfragen**: Fragt eine Website nach Benachrichtigungen, Standort, Mikrofon oder Kamera, erscheint unter dem Symbol links in der Adressleiste eine schlichte Karte im Stil der übrigen Dialoge: ein farbiges Symbol je Berechtigung, eine kurze Frage, wer was möchte, und darunter die Antworten, „Erlauben“ in der Akzentfarbe des gewählten Designs (hell und dunkel). Mikrofon, Kamera und Standort bieten „Immer erlauben“, „Nur dieses Mal“ und „Nie erlauben“, Benachrichtigungen „Erlauben“ und „Nie erlauben“. Die Abfrage zum Speichern eines Passworts sieht genauso aus. Ist eine Website erlaubt, der Standortdienst des Systems aber aus, sagt die Karte das und öffnet auf Wunsch die Standort-Einstellungen des Systems (unter GNOME „Datenschutz und Sicherheit > Ort“, unter Windows „Datenschutz > Standort“).
> - **Automatische Wiedergabe**: Standardmäßig spielen Websites weder Videos noch Audio von selbst ab, erst nach einem Klick in die Seite. Unter Einstellungen → Berechtigungen lässt sich der Standard auf „Audio blockieren“ (stumme Videos laufen), „Bei Ton fragen“ (der Browser fragt einmal pro Website, „Erlauben“ lädt die Seite neu und spielt ab) oder „Audio und Video erlauben“ stellen; Ausnahmen für einzelne Websites gibt es dort und im Website-Menü.
> - **Linkziel als Karte**: Fährt die Maus über einen Link, zeigt eine kleine, abgerundete Karte unten am Rand der Seite, wohin er führt, mit hervorgehobener Domain.
> - **Profile**: Einstellungen → Profile legt eigene Profile mit Name und Farbe an, öffnet, bearbeitet und löscht sie. Gelöschte Profile landen im Papierkorb und lassen sich wiederherstellen.
> - **Einheitliche Schrift**: Menüs, Auswahllisten, Dialoge, Popups und die Seiten des Browsers schreiben alle in derselben Größe.
> - **Deutsche Oberfläche**: Menüs, Dialoge, Einstellungen und alle internen Seiten auf Deutsch.
> - **Seiten wie in Chrome und Firefox**: Verlangt eine Seite Arial, Helvetica, Times New Roman oder Courier New, nimmt der Browser die gleich breiten Schriften des Systems (etwa Liberation Sans oder Nimbus Sans), und unbekannte Schriften fallen auf die Serifenschrift zurück. Mit `hyphens: auto` trennt der Browser deutsche und englische Wörter nach Silben, mit eingebauten Trennmustern unter freier Lizenz, und `accent-color` färbt auch Schieberegler und Fortschrittsbalken. Datumsfelder, Zahlen und Datumsangaben einer Seite folgen der eingestellten Sprache (3.12.2026, 12:30), Knöpfe von Formularen und Prüfmeldungen sind deutsch („Datei auswählen“, „Senden“, „Bitte füllen Sie dieses Feld aus.“).
> - **Fehler- und Absturzseiten**: Ist eine Website nicht erreichbar, zeigt der Browser eine Karte mit dezent farbigem Symbol je Fehlerart (Adresse nicht gefunden, Server antwortet nicht, Zeitüberschreitung, keine sichere Verbindung, Seite nicht gefunden, kein Zugriff, Serverfehler, blockiert), einer klaren Überschrift und kurzen Tipps „Was du tun kannst“. HTTP-Fehler wie 404 oder 500 werden auf Deutsch erklärt. Stürzt ein Tab ab oder geht ihm der Speicher aus, erscheint eine ebenso gestaltete Karte mit „Neu laden“ und dem Absturzbericht. Hell und dunkel.
> - **Moderne Dialoge**: Passkey erstellen und verwenden, Master-Passwort und PIN des Sicherheitsschlüssels erscheinen in modernen Dialogen mit dezent farbigem Symbol (violetter Schlüssel, bernsteinfarbenes Schloss, türkiser Sicherheitsschlüssel).
> - **Website-Meldungen**: Meldungen, Rückfragen und Eingaben von Websites (`alert`, `confirm`, `prompt`) erscheinen im Stil der übrigen Dialoge, unter der Adressleiste über der abgedunkelten Seite: das Symbol der Website im dezent getönten Kreis, fett die Website („caldav.example.com meldet“) und darunter der Hinweis, dass die Nachricht von der Website stammt und nicht vom Browser. Zu lange Adressen werden vorne gekürzt, damit der Teil, der die Website benennt, immer sichtbar bleibt; Adressen mit Sonderzeichen stehen in Punycode. Schlichte Schaltflächen „Abbrechen“ und „OK“ (in der Akzentfarbe) ohne Systemsymbole; Eingabe bestätigt, Escape bricht ab, Pfeiltasten und Tab wechseln zwischen den Schaltflächen. Unter Linux und Windows.
> - **Update-Dialog**: „Nach Updates suchen“ antwortet in einem modernen Dialog mit eigener Titelleiste, in deren Mitte das Logo direkt vor dem Namen Dumango Browser steht, und mit dezent farbigem Symbol: grüner Haken, wenn alles aktuell ist, blauer Pfeil mit alter und neuer Version, wenn ein Update bereitsteht, und ein roter Hinweis mit „Erneut versuchen“, wenn die Suche fehlschlug.
> - **Downloads**: Die Seite about:downloads listet die Downloads nach Heute, Gestern und Älter, mit Suche, einer Karte je Datei mit dezent farbigem Dateityp, Größe, Quelle, Zeit und Fortschrittsbalken mit Prozent, Geschwindigkeit und Restzeit. Öffnen, Im Ordner anzeigen, Pausieren, Fortsetzen, Abbrechen und Erneut herunterladen liegen als Symbole an der Karte, Adresse kopieren und Entfernen im ⋮-Menü; „Liste leeren“ räumt die abgeschlossenen Einträge weg, die Dateien bleiben. Der Download-Knopf in der Werkzeugleiste trägt einen Ring, der sich mit dem Fortschritt füllt; seine Liste zeigt je Datei Prozent, „13,2 von 60 MB · noch 31 Sek.“ und die Geschwindigkeit, mit sanft gleitendem Balken, der bei „Bewegung reduzieren“ springt. Die Anzeige wird höchstens viermal pro Sekunde neu gezeichnet und ist für Screenreader beschriftet. Unter Linux und Windows.
> - **Download-Einstellungen**: Ein eigener Bereich „Downloads“ in den Einstellungen wie bei Brave: Speicherort mit vollem Pfad, „Ändern…“ öffnet den Ordnerdialog des Browsers, „Zurücksetzen“ kehrt zum Download-Ordner des Systems zurück, und „Vor dem Download fragen, wo gespeichert werden soll“ lässt jeden Download sofort beginnen und dort landen, wo du ihn speicherst. Den Ordner legt nur der Dialog des Browsers fest, keine Website; Ordner mit Einstellungen oder selbststartenden Programmen (etwa Autostart) nimmt der Browser nicht an, und ist der gewählte Ordner nicht erreichbar (USB-Stick abgezogen), landen Downloads im Standardordner. Unter Linux und Windows.
> - **Neuer Tab mit Logos und Wetter**: Die Favoriten zeigen das aktuelle Logo ihrer Website, frisch von der Website geladen. Unten rechts zeigt eine Wetterkarte das aktuelle Wetter der gewählten Stadt in °C mit farbigem Symbol, Höchst- und Tiefstwert, gefühlter Temperatur, Wind und Aktualisieren-Knopf; die Daten kommen kostenlos und ohne Konto von Open-Meteo, erst nachdem eine Stadt gewählt wurde. Wie bei Brave lässt sich die Suchmaschine direkt im Suchfeld per Klick auf ihr Logo wählen; die Auswahl, die Stadt und die ausgeblendeten Bereiche bleiben gespeichert.
> - **Geordnete Einstellungen**: Die Kategorien folgen einer festen Reihenfolge von Allgemein über Datenschutz, Passwörter und Banking bis Erweitert und Über; die Einstellungen öffnen bei Allgemein. Jede Kategorie hat ein farbiges Symbol, ihre Einstellungen stehen in abgerundeten Boxen. Jede Einstellung hat eine kurze Beschreibung; Hintergründe stehen hinter „Mehr erfahren“ und öffnen sich auch, wenn die Suche dort etwas findet. Alle Auswahllisten und Felder sind gleich breit und rechtsbündig, in schmalen Fenstern rutschen sie unter den Text.
> - **Zeitzone**: Unter Einstellungen → Allgemein → Region lässt sich die Zeitzone wählen, in der Websites und die Seiten des Browsers Uhrzeiten anzeigen. Standard ist Europa/Berlin, auf Wunsch die Zeitzone des Systems.
> - **Tabgruppen**: Tabs in benannte, farbige Gruppen zusammenfassen, per Klick auf den Gruppennamen ein- und ausklappen, waagerecht wie senkrecht. Gruppen werden mit der Sitzung gespeichert und nach dem Neustart wiederhergestellt.
> - **Zuletzt geschlossen**: Die zehn zuletzt geschlossenen Tabs und Fenster direkt im Verlauf-Menü.
> - **Schnelle Canvas-Grafik zum Auslesen**: Liest eine Seite eine Canvas immer wieder aus (Bildfilter, Spiele, Zeichen-Apps), zeichnet diese wie bei Chrome und Firefox ab dem dritten Auslesen im Arbeitsspeicher statt auf der Grafikkarte, sodass nicht jedes Auslesen auf die Grafikkarte warten muss; angezeigt wird sie weiter über die Grafikkarte. Läuft unter Linux und Windows.
> - **Schneller Start mit angehefteten Tabs**: Beim Start lädt nur der Tab im Vordergrund sofort. Angeheftete Tabs zeigen zuerst Symbol und Titel aus dem Verlauf und laden im Hintergrund nach, sobald der vordere Tab fertig ist, zwei bis vier gleichzeitig wie bei Chrome, einer nach dem anderen gestartet; ein angeklickter Tab lädt sofort. Das Fenster bleibt dabei bedienbar, auch wenn der Rechner gerade stark ausgelastet ist: Wiederherstellen, Favicons und Wörterbücher laufen im Hintergrund, und jeder Tab baut sein Dialogfenster erst, wenn eine Seite eines braucht. Mit 36 angehefteten Tabs ist der sichtbare Tab so in 2,8 statt 5,0 Sekunden geladen, und das Fenster steht fast sofort. Läuft unter Linux und Windows.
> - **Angeheftete Tabs bleiben, Wiederherstellen nach Absturz**: Angeheftete Tabs kommen beim nächsten Start immer wieder, auch wenn ihr Fenster geschlossen wurde, während ein anderes offen blieb; weg sind sie erst, wenn du sie einzeln schließt oder löst. Wurde Dumango unerwartet beendet (Absturz, Abschuss, Stromausfall), sind die angehefteten Tabs sofort wieder da, und eine dezent farbige Leiste über der Seite meldet „Dumango wurde unerwartet beendet.“ mit der Zahl der Tabs und dem Knopf „Tabs wiederherstellen“ für alle übrigen Tabs und Fenster, wie bei Brave. Läuft unter Linux und Windows.
> - **Daten übernehmen**: Beim ersten Start und in den Einstellungen übernimmt der Browser Lesezeichen und Verlauf aus Firefox, Chrome, Brave und Opera, auch aus Flatpak- und Snap-Installationen, und Passwörter aus deren CSV-Exportdatei. Bei Firefox, Chrome, Brave und Opera kommen die Passwörter auch direkt herüber, ohne Exportdatei: Bei Chrome, Brave und Opera holt der Browser den Schlüssel aus dem Schlüsselbund des Systems (unter Windows über DPAPI), bei Firefox aus dessen key4.db; die Passwörter werden sofort verschlüsselt gespeichert. Ein Firefox mit Hauptpasswort wird erkannt, seine Passwörter kommen dann über die Exportdatei. Übernommen wird das zuletzt benutzte Profil.
> - **Service Worker**: Registrierte Service Worker laufen mit `install`, `activate` und `waitUntil`, steuern die Seiten in ihrem Bereich und beantworten deren Anfragen über `fetch`-Ereignisse. Der Cache Storage bleibt dauerhaft im Profil erhalten, für Seiten wie für Service Worker, mit Inhalt, Status und Kopfzeilen der Antworten; er lässt sich mit den Website-Daten löschen, private Fenster und das Banking-Fenster halten ihn nur im Speicher. Auch die Registrierungen bleiben im Profil: Nach einem Neustart steuert der Worker die Seiten seines Bereichs wieder und beantwortet ihre Anfragen. Auch Seitenaufrufe gehen über den Worker, sodass eine Web-App ihre Seiten offline aus ihrem Cache lädt, beim Neuladen und bei Links innerhalb der Website; den Inhalt einer Seite nimmt der Browser dabei nur von einem Prozess, der ausschließlich diese Website gezeigt hat, und nur wenn das Profil eine Registrierung dieser Website für die Adresse hat. Wie in anderen Browsern sind sie für alle Websites an, nicht aber in privaten Fenstern, im Banking-Fenster, in fremden eingebetteten Frames und bei Websites mit blockierten Cookies; unter Einstellungen → Erweitert lassen sie sich abschalten. Geprüft mit zwölf großen Websites, darunter YouTube, WhatsApp Web, Element, Excalidraw und Squoosh. Seiten und Worker tauschen Nachrichten über `postMessage` und die Clients-API aus. `update()` holt das Skript neu und installiert nur dann einen neuen Worker, wenn sich sein Inhalt geändert hat; `unregister()` entfernt die Registrierung samt Workern. Geänderte Caches werden gesammelt gespeichert, und zwar nur die neuen Antworten; einzelne Antworten über 16 MB bleiben im Arbeitsspeicher, damit der Browser flüssig bleibt. Antworten, die der Server mit `no-store` markiert hat (bei Seiten auch `no-cache` oder beim Neuladen), zeigt der Browser nie veraltet aus dem Cache eines Workers, sondern holt sie aus dem Netz, wobei er die Antwort nimmt, die der Worker für seinen Cache gerade selbst holt, statt die Seite ein zweites Mal anzufragen; nur ohne Netz dient die Antwort des Workers, damit Offline-Apps weiter funktionieren. Ein Worker darf nach dem Neuladen seiner Seite noch 10 Sekunden zu Ende arbeiten, damit seine Cache-Aktualisierungen erhalten bleiben, und neue Worker-Skripte einer Website kommen beim Laden ihrer Seiten von selbst (Soft Update). Pro Website sind höchstens 1 GB Cache erlaubt. Werden die Daten einer Website gelöscht, stoppt ihr Worker sofort, ohne Neustart. Navigation Preload (`registration.navigationPreload` mit `enable()`, `disable()`, `setHeaderValue()`, `getState()`): Während der Worker startet, lädt der Browser die Seite schon mit der Kopfzeile `Service-Worker-Navigation-Preload` aus dem Netz und gibt sie dem Worker als `event.preloadResponse`; beantwortet der Worker die Seite nicht selbst, nimmt der Browser diese Antwort, statt die Seite ein zweites Mal anzufragen. Die Einstellung bleibt mit der Registrierung im Profil, ungültige Kopfzeilenwerte werden abgelehnt. Weiterleitungen, die ein Worker oder ein Navigation Preload liefert (etwa zur Anmeldeseite), folgt der Browser genauso wie Weiterleitungen aus dem Netz, auch wenn der Worker die Seite mit `fetch(event.request)` weiterreicht. Auch iframes und Frames einer Website steuert ihr Worker, wie in anderen Browsern, und sie können selbst Worker registrieren; Anfragen von embed- und object-Elementen erreichen ihn nie. Anfragen mit Inhalt (etwa POST-Formulare, `fetch()` und XHR mit Body) gehen ebenfalls über das `fetch`-Ereignis des Workers. `clients.claim()` übernimmt die offenen Seiten seines Bereichs sofort, und `clients.matchAll()` und `clients.get()` finden alle Fenster und Frames der Website, nicht nur die Seite, die den Worker gestartet hat. Ein Worker-Skript, das nicht lädt, einen Syntaxfehler hat oder beim Start eine Ausnahme wirft, wird von `register()` und `update()` mit einem TypeError abgelehnt und nie installiert; das Skript wird dabei nur einmal geladen. Das Skript des Workers und die Skripte, die er mit `importScripts()` lädt, bleiben mit der Registrierung im Profil, sodass eine Web-App auch nach einem Neustart offline startet; `update()` vergleicht auch die importierten Skripte. Der laufende Worker wird bei Navigationen in seinem Bereich übernommen statt neu gestartet. Ein neuer Worker wartet wie im Standard, solange Seiten den alten nutzen, außer er ruft `skipWaiting()`. `self.registration.update()` und `unregister()` wirken auch im Worker, `client.postMessage()` erreicht alle Fenster und Frames, mit dem Worker als `source`. Opake Antworten bleiben nach einem Neustart im Cache und zählen für `navigator.storage.estimate()` mit einem zufälligen Aufschlag, damit eine Seite ihre Größe nicht erfährt. Die Grenze von 1 GB gilt auch für Antworten ohne Längenangabe, und der Browser speichert höchstens 2 GB Daten einer Website. Die Antwort eines Workers wird auf Seiten mit `Cross-Origin-Embedder-Policy` wie eine aus dem Netz auf `Cross-Origin-Resource-Policy` geprüft. Ein Worker, der eine Anfrage 120 Sekunden lang nicht beantwortet oder in einer Endlosschleife hängt, wird beendet, und die Anfrage geht ins Netz. Registrierungen, die ein Tab ändert, gelten sofort auch in anderen Tabs der Website. Wird ein Frame oder eine Seite geschlossen, während der Browser ihren Worker auf ein Update prüft, endet die Prüfung mit ihr und hält keine weiteren Registrierungen der Website auf. Geprüft mit den Service-Worker-Tests der Web Platform Tests und 20 großen Websites. Regressionstests in `Tests/ServiceWorker` laufen vor jedem Release.
> - **IndexedDB**: Die Datenbanken einer Website bleiben im Profil erhalten, mit Version, Objektspeichern, Indizes, Einträgen und dem Zähler für automatische Schlüssel. Nach jeder abgeschlossenen Schreib-Transaktion speichert der Browser die geänderten Datenbanken kurz darauf gesammelt; gelöschte Datenbanken verschwinden auch aus dem Profil. Private Fenster und das Banking-Fenster halten sie nur im Arbeitsspeicher, mit den Website-Daten lassen sie sich löschen. Datenbanken über 64 MB und die von Workern bleiben im Arbeitsspeicher.
> - **Origin Private File System (OPFS)**: Websites bekommen ihr eigenes, privates Dateisystem über `navigator.storage.getDirectory()`, wie in Chrome, Firefox und Safari. Ordner und Dateien lassen sich anlegen, auflisten, lesen, verschieben und löschen; `createWritable()` schreibt in eine Arbeitskopie, die erst beim Schließen die Datei ersetzt (auch per `pipeTo()`), und in Workern liest und schreibt `createSyncAccessHandle()` direkt, etwa für SQLite-Datenbanken im Browser. KI-Chats wie venice.ai speichern so Bilder und Verläufe lokal. Die Dateien verwahrt der Browser-Prozess, nicht die Webseite selbst: pro Website und Einbettung getrennt, mit Sperren gegen gleichzeitiges Schreiben und einer Obergrenze von 10 GB pro Website. Sie erscheinen unter „Website-Daten verwalten“, verschwinden mit den Website-Daten, private Fenster und das Banking-Fenster halten sie nur im Arbeitsspeicher. Läuft unter Linux und Windows.
> - **Speicher-Partitionierung**: Eingebettete fremde Websites, etwa Tracker in Rahmen, bekommen für jede Website, auf der sie stecken, einen eigenen lokalen Speicher, Sitzungsspeicher, IndexedDB und Cache Storage. So können sie Nutzer nicht über Website-Grenzen hinweg wiedererkennen. „Website-Daten löschen“ entfernt auch, was fremde Rahmen auf der Website gespeichert haben.
> - **Schutz vor Tracking über Adressen**: Links verlieren Tracking-Parameter wie utm_*, fbclid oder gclid, Klick-Weiterleitungen von Google, Facebook, YouTube und Co. werden übersprungen, fremde Websites sehen als Referrer nur die Herkunft, und BroadcastChannel ist pro Website getrennt. Der Fingerprinting-Schutz verrauscht zusätzlich Audio-Auswertungen und zeigt Seiten nur verbreitete Schriften.
> - **Leisten wie bei Brave**: Home-Knopf neben Neu laden, Lesezeichenleiste mit Favicons und Ordnern standardmäßig sichtbar, kompakte Tabs mit „+“ direkt daneben. Die Startseite des Haus-Symbols ist unter Allgemein → Start einstellbar (neuer Tab oder eigene Adresse), das Symbol lässt sich ausblenden. Beim Aktualisieren der Schutz- und Filterlisten zeigen ein Fortschrittsbalken und je Liste eine Statuszeile, was geschieht. Die Einstellungen sind in die Gruppen Grundlagen, Schutz und System sortiert. Die Suchmaschinen zeigen ihre farbigen Logos, mitgeliefert statt zur Laufzeit geladen.
> - **Menüknopf mit Dumango-Zeichen**: Oben links zeigt der Menüknopf ein „D“ in Violett mit orangem Mangoblatt, klar auch in kleiner Größe und mit helleren Tönen im dunklen Design.
> - **Favicons in den Einstellungen**: Die Listen von Websites (Inhaltsblocker, Passwörter, Passkeys, Website-Daten) zeigen das Favicon jeder Seite, aus dem lokalen Verlauf, ohne die Seite anzufragen.
> - **Anruf aus dem neuen Tab**: Die Karte „Anruf starten“ öffnet einen Video- und Sprachanruf mit Chat in Jitsi Meet, ohne Konto, in einem Raum mit zufälligem oder eigenem Namen; ein Einladungslink tritt dem Raum bei. Danach lässt sich der Link kopieren oder per E-Mail verschicken. Optional gibt es ein Raumpasswort: Sobald man sich im Anruf als Gastgeber mit Google oder GitHub anmeldet, setzt der Browser das Passwort und schaltet die Lobby ein; die Einladung enthält das Passwort nie, es lässt sich getrennt kopieren. Die Kamera ist zu Beginn aus und lässt sich im Anruf einschalten; die Karte lässt sich im neuen Tab ausblenden.
> - **Push-Abos**: Websites können über `registration.pushManager` Push-Nachrichten abonnieren (`subscribe()`, `getSubscription()`, `unsubscribe()`, `toJSON()`), mit Benachrichtigungs-Erlaubnis und gültigem Server-Schlüssel. Der Browser hält dafür eine Verbindung zum Push-Dienst von Mozilla, nur solange es Abos gibt und automatische Verbindungen unter Datenschutz erlaubt sind; Abos und ihre Schlüssel liegen verschlüsselt im Profil. Nachrichten erreichen den Service Worker als `push`-Ereignis, der daraus Benachrichtigungen zeigt; ein Klick darauf erreicht ihn als `notificationclick` und darf ein Fenster öffnen, etwa den passenden Chat. Ist keine Seite der Website offen, startet der Browser dafür ein verstecktes, leeres Dokument der Website, das nichts von ihr lädt und nur den Service Worker ausführt, und schließt es 30 Sekunden nach der letzten Nachricht. Unter Einstellungen → Allgemein → Push-Nachrichten lassen sich Push-Nachrichten ganz ausschalten und Abos entfernen; wer die Benachrichtigungs-Erlaubnis verliert, verliert auch das Abo, und jede Website bekommt höchstens 120 Nachrichten pro Stunde.
> - **Websites als Apps**: Seiten mit Web-App-Manifest lassen sich über ein Symbol in der Adressleiste als App installieren. Die App öffnet in einem eigenen Fenster ohne Tabs und Adressleiste, steht unter Linux im Anwendungsmenü, und Links nach außen öffnen im Browser. Verwalten und deinstallieren unter Einstellungen → Allgemein → Installierte Apps; der Startmenü-Eintrag unter Windows folgt.
> - **Erweiterungen**: Einstellungen → Allgemein → Erweiterungen installiert Erweiterungen für Firefox (.xpi) und Chrome (.zip, .crx) aus einer Datei. Ersetzt eine Datei eine schon installierte Erweiterung gleichen Namens, sagt der Browser das vorher, nennt neue Rechte und ersetzt sie erst nach „Ersetzen“. Content-Scripts, Hintergrundseite, Popup und Knopf in der Werkzeugleiste (mit Abzeichen) laufen; die Seiten der Erweiterung bekommen `runtime` mit Nachrichten und Ports, `storage`, `i18n`, `tabs`, `windows`, `scripting`, `action`, `alarms`, `permissions` und `webNavigation`. Jede Erweiterung hat einen eigenen Ursprung (`dumango-extension://`) und für ihre Hintergrundseite einen eigenen Prozess; Websites laden nur Dateien, die die Erweiterung freigibt. Private Fenster und das Banking-Fenster führen keine Erweiterungen aus. Eine Erweiterung erreicht nur Frames von Websites, für die sie Rechte hat, auch eingebettete Seiten anderer Websites nicht; `activeTab` gilt erst, wenn du die Erweiterung im Tab aufrufst, und nur bis die Website wechselt. Noch nicht: Kontextmenüs, Tastenkürzel, webRequest und Benachrichtigungen von Erweiterungen (die Aufrufe schaden nicht).

> [!NOTE]
> **Lesen und Lesezeichen**
>
> - **Leseansicht**: Artikel in ruhiger Typografie mit ganzen Sätzen und sauberen Absätzen, nur bei erkennbaren Artikeln angeboten, mit Hell-, Sepia- und Dunkelmodus, sieben Schriftgrößen und Lesezeit. Aufruf über das Symbol in der Adressleiste oder <kbd>Strg</kbd>+<kbd>Alt</kbd>+<kbd>R</kbd>. Skripte und Styles der Seite werden nie übernommen.
> - **Leseliste**: „Zur Leseliste“ in der Leseansicht speichert den Artikeltext im Profil, sodass er sich später auch ohne Internetverbindung lesen lässt. `about:readinglist` (Menü Verlauf → Leseliste anzeigen) listet alle Artikel mit Suche, Filter ungelesen/gelesen und Entfernen.
> - **Modernes Lesezeichen-Menü**: Durchsuchbare Baumansicht mit Favicons und aufklappbaren Ordnern statt verschachtelter Untermenüs.
> - **Lesezeichen per Maus ordnen**: Einträge und Ordner aus der durchsuchbaren Liste eines Ordners oder des »-Knopfs lassen sich mit der Maus in die Lesezeichenleiste ziehen, dort an eine beliebige Stelle setzen oder in einen Ordner der Leiste legen. Eine Einfügemarke zeigt, wo der Eintrag landet, ein Ordner leuchtet auf, wenn er ihn aufnimmt, und Escape bricht ab. In der Leiste selbst lassen sich Einträge ebenso umsortieren.
> - **Doppelte Lesezeichen**: Findet Lesezeichen, die zur selben Seite führen, zeigt vor dem Zusammenführen, welche bleiben und welche entfernt werden, und übernimmt fehlende Titel. Ordner lassen sich in der Lesezeichenverwaltung per Drag-and-drop verschieben.
> - **Speichersparmodus**: Einstellungen → Tabs und Speicher entlädt Tabs, die du länger nicht angesehen hast, in vier Stufen wie bei Chrome und Brave: Aus, Moderat (nach 4 Stunden), Ausgewogen (nach 1 Stunde und sobald der Speicher knapp wird, Standard) und Maximal (nach 15 Minuten und bei knappem Speicher). Wird der Speicher fast ganz knapp, entlädt der Browser in jeder Stufe Tabs, bevor das System Programme beendet. Tabs, die Ton abspielen, Mikrofon oder Standort nutzen, etwas herunterladen, ungespeicherte Eingaben haben oder angeheftet sind, bleiben geladen. Über die Liste „Immer aktiv lassen“ bleiben Tabs bestimmter Websites (samt Subdomains) geladen, etwa Web-Apps wie bei Brave. Bei knappem Speicher geht zuerst der Tab, der am meisten Arbeitsspeicher frei macht und am längsten nicht angesehen wurde; kommt ein einzelner Renderer an seine Obergrenze, entlädt der Browser einen seiner Hintergrundtabs, statt alle seine Tabs zu verlieren. Ein entladener Tab lädt beim Anklicken neu, sein Vorschaufenster zeigt, wie viel Arbeitsspeicher frei wurde, und nach dem Neuladen sagt eine Leiste, dass der Tab entladen war. Tabs, die im Hintergrund bleiben (etwa angeheftete), geben Caches und nicht mehr gebrauchten Speicher nach 10 Sekunden und danach alle 15 Minuten frei, ohne neu zu laden; die Speicheranzeige zählt bereits freigegebenen Speicher nicht mehr mit, und die Tab-Vorschau zeigt, wie viel ein solcher Tab im Hintergrund freigegeben hat. Läuft unter Linux und Windows.
> - **Zurück ohne Wartezeit**: Ein Zurück/Vorwärts-Cache hält die drei zuletzt verlassenen Seiten einer Website bis zu zehn Minuten eingefroren im Speicher. Beim Zurück- oder Vorwärtsgehen erscheinen sie sofort und genau so, wie sie verlassen wurden. Seiten mit Frames, unload-Handlern, offenen Verbindungen oder „no-store“ sowie private Fenster bleiben außen vor. Wird der Arbeitsspeicher knapp, gibt der Browser diese Seiten in allen Tabs frei; sie laden dann beim Zurückgehen neu.
> - **Festplatten-Cache mit automatischer Größe**: Wie Firefox und Chrome wählt der Browser die Größe des HTTP-Caches selbst: 2 % des freien Speicherplatzes, mindestens 80 MiB (aber nie mehr als ein Zehntel des freien Platzes) und höchstens 1 GiB statt bisher fest 5 GiB. Unter Einstellungen → Erweitert lässt sich ein fester Wert in MiB eintragen (0 = automatisch); dort steht auch, welche Größe gerade gilt. Wird die Grenze gesenkt, löscht der Browser sofort die am längsten nicht genutzten Einträge. Läuft unter Linux und Windows.

> [!NOTE]
> **Projekt und Updates**
>
> - **Fehler melden auf Codeberg**: Das Feedback-Menü öffnet ein vorausgefülltes Issue in diesem Repository.
> - **Eigene Update-Prüfung**: Neue Versionen werden über die Release-Liste dieses Repositorys gefunden. Die Liste ist signiert, läuft ab und kann nicht auf einen älteren Stand zurückgesetzt werden; Pakete kommen mit Prüfsumme und Signatur, RPM-Pakete zusätzlich mit eingebauter GPG-Signatur, die rpm und dnf selbst prüfen.
> - **Cookies verschlüsselt**: Die Werte der Cookies, mit denen du bei Websites angemeldet bleibst, liegen mit AES-256-GCM versiegelt im Profil; der Schlüssel liegt im Schlüsselbund des Systems.
> - **Bankseiten erkennen** (145 Banken, Zahlungsdienste, Krypto-Börsen und ELSTER, dazu Muster für regionale Sparkassen und Volksbanken): Tippst du die Adresse einer Bank oder von PayPal in einem normalen Fenster ein, fragt ein Dialog, ob sie im Banking-Fenster öffnen soll („Im Banking-Fenster öffnen“, „Hier fortfahren“, „Nicht mehr fragen für diese Seite“); das Adressfeld solcher Seiten ist dezent rot. Eine Seite, die nur nach einer Bank klingt (etwa `sparkasse-irgendwas.de`), gilt nicht als Bank: Sie bekommt keine rote Adresszeile, und der Dialog warnt, dass sie gefälscht sein kann. Erkannt wird nur über die mitgelieferte Liste und deine eigenen Banken, ohne Netzabfrage; Seiten von Suchmaschinen gelten nie als Bank, auch wenn du nach einer Bank suchst.
> - **Favoriten wie bei Brave**: bis zu 12 Kacheln in zwei Reihen zu sechs, per Maus innerhalb der Reihe umsortieren (die Kachel rastet ein und springt zurück, wenn sie außerhalb der Reihe oder mit Escape losgelassen wird) oder per Tastatur (Leertaste aufnehmen, Pfeiltasten verschieben, Leertaste ablegen), mit dem Stift bearbeiten, Namen ohne „www.“; Umschalter „Favoriten“ / „Häufig besucht“ (aus dem lokalen Verlauf).
> - **Browser-Update in den Einstellungen**: eigener Bereich mit installierter Version, „Jetzt nach Updates suchen“, Zeitpunkt der letzten Suche und Intervall der automatischen Suche (stündlich, alle 4 Stunden, täglich, alle 2 Tage, wöchentlich oder aus). Eine neue Version öffnet den Update-Dialog. Die signierte Liste kommt von git.dumango.com; antwortet eine Adresse nicht, probiert die Suche nacheinander die weiteren Adressen dort und auf Codeberg.
> - **Update mit einem Klick** (Fedora/RPM, ab 2026.48.131): „Nach Updates suchen“ bietet „Jetzt installieren“ an, lädt das RPM aus den [Releases](https://git.dumango.com/msdong/Dumango_Browser/releases) dieses Repositorys, prüft Größe und SHA-256 gegen die signierte Liste und installiert es nach einer Passwortabfrage; danach startet „Neu starten“ den Browser mit allen Fenstern und Tabs neu. Ein Paket, das nicht passt, wird gelöscht und nichts installiert. Wird die Passwortabfrage abgebrochen, bleibt die bisherige Version unverändert, und „Erneut versuchen“ installiert das schon geprüfte Paket ohne neuen Download, ebenso wenn gerade eine andere Installation läuft (etwa die automatischen Updates von Ubuntu). Unter Ubuntu, Linux Mint und Debian installiert der Browser das .deb auf dieselbe sichere Weise über pkexec (das Paket empfiehlt es); PackageKit dient nur, wo pkexec fehlt und PackageKit das Paket als versiegelte Datei statt als Pfad annimmt. Unter Windows lädt der Browser den signierten Installer, prüft Größe und SHA-256 und installiert ihn nach der Rückfrage der Benutzerkontensteuerung; danach startet er mit allen Fenstern und Tabs neu, und schlägt die Installation fehl, kehrt der Installer zur bisherigen Version zurück.

> [!NOTE]
> **Weitere neue Funktionen**
>
> - **Rechtschreibprüfung unter Linux**: lokal mit den Wörterbüchern des Systems (Enchant), Deutsch und Englisch gemischt, mit Korrekturvorschlägen im Kontextmenü.
> - **Seiten übersetzen unter Linux**: lokal mit Bergamot, der Übersetzung von Firefox; die Sprachmodelle lädt der Browser bei Bedarf und prüft sie, der Text der Seite verlässt den Rechner nicht.
> - **Adressen ausfüllen**: Gespeicherte Adressen (verschlüsselt wie die Passwörter) setzt der Browser per Auswahl in Bestell- und Kontaktformulare ein.
> - **DNS über HTTPS**: Cloudflare, Quad9, Mullvad oder ein eigener Server, damit die Namen der besuchten Seiten verschlüsselt aufgelöst werden. Auch ein DNS-Server im Heimnetz wie Pi-hole, AdGuard Home oder Ferrous DNS lässt sich eintragen (UDP, TLS oder HTTPS); das Eingabefeld versteht ganze Adressen wie `192.0.2.10:53` und erklärt falsche Eingaben. Blockiert ein DNS-Filter eine Adresse (Antwort 0.0.0.0), sagt die Fehlerseite das und nennt den Ausweg, statt „Der Server antwortet nicht“ zu melden.
> - **Passwörter sichern**: Export und Import als Datei, verschlüsselt mit einem eigenen Passwort (Argon2id und AES-256-GCM), außerdem als passwortgeschützte Bitwarden-Datei und, nach Warnung, als unverschlüsselte CSV.
> - **Screenshots**: Das Symbol rechts in der Adressleiste nimmt den sichtbaren Bereich, die ganze Seite samt Scrollbereich oder einen per Ziehen gewählten Bereich auf. Gefragt wird immer, wohin die Datei gespeichert wird; im privaten und im Banking-Fenster bleibt dabei keine Spur des Speicherorts zurück.
> - **Passkeys direkt im Benutzerfeld** (conditional mediation): Seiten wie Google oder GitHub bieten ihre Passkeys in der Auswahlliste des Anmeldefelds an, neben gespeicherten Passwörtern und einem Sicherheitsschlüssel.
> - **Browserkennung wie Chrome** (wie bei Brave): keine Warnungen vor unbekannten Browsern mehr, kleinerer Fingerabdruck; unter Einstellungen → Erweitert lässt sich „Als Ladybird zu erkennen geben“ einschalten. Nur gegenüber Google und Cloudflare nennt der Browser zusätzlich „Ladybird“: Deren Anmelde- und Bot-Prüfungen (Google-Konto, Cloudflare Turnstile) weisen einen Browser ab, der sich nur als Chrome ausgibt.
> - **Seite funktioniert nicht…** (Hilfe-Menü und Kontextmenü): speichert Beschreibung, Screenshot, Adresse, Fehlermeldungen der Seite und Browserkonfiguration lokal in einem Ordner unter Downloads, ohne etwas zu senden.

### Sicherheit

> [!IMPORTANT]
> - **Sandbox-Ausbruch behoben:** Ein per Sandbox ohne Skripte eingebettetes Dokument konnte über einen `javascript:`-Link in einem Popup doch Skript ausführen. Dumango Browser beachtet jetzt die Sandbox des Auslösers.
> - **`--disable-sandbox` nur in Entwickler-Builds:** Release-Builds lassen sich nicht mehr ohne Prozess-Sandbox starten, und auch die Umgebungsvariable `LADYBIRD_SANDBOX_DEBUG` ändert an ihrer Sandbox nichts.
> - Zusätzliche Sandbox-Tests aus der Web Platform Test Suite.
> - **Cookies bleiben im Netzwerkprozess:** Den Cookie-Header setzt der Netzwerkprozess selbst, und was `Set-Cookie` sagt, speichert er über den Browserprozess, bevor die Antwort weitergeht. Seiten-Prozesse bekommen die Felder `Set-Cookie` nie zu sehen und können keinen eigenen Cookie-Header mitschicken; HttpOnly-Cookies erreichen einen Renderer damit auf keinem Weg, wie in Chrome. `document.cookie` und Logins funktionieren wie bisher. Nur Tests und WebDriver-Sitzungen sehen die Felder weiter.
> - **Lokale Dateien unter Windows abgeschottet:** Eine geöffnete lokale HTML-Datei darf auch unter Windows nur ihren eigenen Ordner lesen (nie ein ganzes Laufwerk, den Benutzerordner oder das Profil), geprüft an der tatsächlich geöffneten Datei, sodass Verknüpfungen und Junctions nicht hinausführen.
> - **Kein Renderer ohne Sandbox:** Auf Systemen ohne Renderer-Sandbox (etwa FreeBSD) startet kein Seiten-Prozess, statt ungeschützt zu laufen.
> - **Update-Installation manipulationssicher:** Beim Update mit einem Klick installiert ein root-eigenes Hilfsprogramm nur eine Kopie des Pakets, die außer root niemand ändern kann und die es vorher mit der SHA-256 aus der signierten Liste prüft, unter Fedora wie unter Ubuntu, Linux Mint und Debian. Andere Software des Benutzers kann das Paket so auch während der Passwortabfrage nicht mehr austauschen; einen Pfad aus dem Benutzerordner bekommt keine Paketverwaltung mehr. Das Hilfsprogramm prüft die Signatur der Versionsliste selbst mit dem Release-Schlüssel, dass sie nicht abgelaufen ist und dass sie genau dieses Paket nennt, sodass auch ein anderes Programm, das es aufruft, nur ein signiertes Release installieren kann, und nie eine ältere Version.
> - **Website-Isolation im Netzwerkprozess (Opaque Response Blocking):** Antworten fremder Websites gibt der Netzwerkprozess einem Seiten-Prozess nur, wenn CORS sie ihm zu lesen erlaubt oder ORB sie als Bild, Video, Skript oder Stylesheet zum Einbetten freigibt, wie Chrome und Firefox nach dem Fetch-Standard. HTML, JSON, XML, PDF und andere Daten fremder Websites sowie Antworten mit `Cross-Origin-Resource-Policy: same-site` oder `same-origin` kommen dort nur als leere Antwort an, wie in Chrome; ihr Inhalt erreicht einen übernommenen Renderer nicht mehr. Seitenaufrufe zu fremden Websites bekommt der startende Prozess nur bis zu den ersten 1445 Bytes, den Rest nur der Prozess der Zielseite.
> - **Renderer-Sandbox unter Windows:** Seiten-Prozesse starten unter Windows mit eingeschränktem Token (keine Rechte, Administratorgruppen nur zum Verweigern) auf niedriger Integritätsstufe, in einem Job-Objekt ohne eigene Prozesse, Zwischenablage und fremde Fenster, und mit Schutzmaßnahmen gegen Exploits (ASLR erzwungen, keine eingeschleusten DLLs, keine von Renderern geschriebenen DLLs). Damit können sie weder Dateien und Registry des Benutzers ändern noch lesen, und weder den Browser noch andere Programme öffnen: Ein Renderer liest nur die Programm- und Ressourcenordner des Browsers. Ohne diese Abschottung startet kein Renderer. Der Bilddekoder, der die Bilder jeder Website verarbeitet, startet genauso abgeschottet. Noch nicht auf einem echten Windows getestet.
> - Automatische Tests prüfen mit jedem Build, dass ein übernommener Renderer unter Linux weder Dateien lesen noch Netzwerk oder Programme erreichen kann, und dass zufällige Nachrichten von Renderern keinen anderen Prozess zum Absturz bringen; dazu gibt es Fuzzer für diese Nachrichten.

Alle Änderungen im Detail stehen im [CHANGELOG](CHANGELOG.md), die Messungen zur Geschwindigkeit in [Documentation/Performance.md](Documentation/Performance.md).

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

Dumango Browser wird aus dem Quellcode gebaut und dann als Paket installiert. Das dauert beim ersten Mal eine Stunde
oder länger, die Schritte selbst sind kurz. Du brauchst eine Internetverbindung und etwa 25 GB freien Speicherplatz.

### Linux

**1. Voraussetzungen installieren**

Fedora:

```bash
sudo dnf install autoconf-archive automake ccache cmake curl git glslang libdrm-devel liberation-sans-fonts \
    libglvnd-devel libtool nasm ncurses-devel ninja-build patchelf pcre2-devel perl-FindBin perl-IPC-Cmd perl-lib \
    libvpx-devel perl-Time-Piece pulseaudio-libs-devel qt6-qtbase-devel qt6-qtmultimedia-devel qt6-qtpositioning-devel qt6-qttools-devel \
    qt6-qtwayland-devel rpm-build tar unzip xcb-util-wm-devel zip zlib-ng-compat-static
```

Debian und Ubuntu:

```bash
sudo apt install autoconf autoconf-archive automake build-essential ccache cmake curl fonts-liberation2 git \
    glslang-tools libdrm-dev libgl1-mesa-dev libncurses-dev libvpx-dev libpcre2-dev libpulse-dev libtool libwayland-dev libxcb-icccm4-dev \
    nasm ninja-build pkg-config python3-venv qt6-base-dev qt6-multimedia-dev qt6-positioning-dev qt6-tools-dev-tools qt6-wayland tar \
    unzip zip
```

Dumango Browser braucht Qt 6.10 oder neuer und CMake 3.30 oder neuer. Ältere Distributionen, etwa Debian 13, liefern
ältere Versionen; was dann zu tun ist, steht in der [Build-Anleitung](Documentation/BuildInstructionsLadybird.md).

Auf allen Distributionen kommt eine Rust-Toolchain dazu, am einfachsten über [rustup](https://rustup.rs/). Danach
ein neues Terminal öffnen:

```bash
curl --proto '=https' --tlsv1.2 -sSf https://sh.rustup.rs | sh
```

**2. Quellcode holen und bauen**

```bash
git clone https://git.dumango.com/msdong/Dumango_Browser.git
cd Dumango_Browser
./Meta/dumango.py build
```

Zum Ausprobieren ohne Installation startet `./Meta/dumango.py run` den frisch gebauten Browser direkt.

**3. Als Paket installieren**

```bash
./Meta/dumango.py package --install
```

Das baut das passende Paket für dein System, ein RPM unter Fedora oder ein Debian-Paket unter Debian und Ubuntu, und
installiert es; dabei wirst du nach deinem Passwort gefragt. Das Paket heißt `dumango-browser-<Version>`, zum
Beispiel `dumango-browser-2026.48.176-1.fc45.x86_64.rpm`, und ersetzt ein älteres `ladybird`-Paket von selbst. Ohne
`--install` liegt es in `Build/packages` und lässt sich so installieren:

```bash
# Fedora (das selbst gebaute Paket ist nicht signiert, daher --nosignature)
sudo rpm -Uvh --nosignature Build/packages/dumango-browser-*.rpm
# Debian und Ubuntu
sudo apt install ./Build/packages/dumango-browser-*.deb
```

Dumango Browser liegt danach unter `/opt/dumango-browser` und erscheint als **Dumango Browser** im Anwendungsmenü; im
Terminal startet er mit `dumango-browser`.

**Aktualisieren**

Ab Version 2026.48.131 geht es im Browser selbst: Menü → „Nach Updates suchen…“ → „Jetzt installieren“. Fertige,
signierte RPM-Pakete für Fedora liegen außerdem unter [Releases](https://git.dumango.com/msdong/Dumango_Browser/releases),
jeweils mit `.sha256`-Prüfsumme und `.asc`-Signatur. Aus dem Quelltext:

```bash
cd Dumango_Browser
git pull
./Meta/dumango.py package --install
```

Lesezeichen, Einstellungen, Passwörter, Passkeys, Verlauf und Downloads bleiben bei jedem Update erhalten: Sie liegen
im Profilordner, den jede Version am selben Ort sucht, und ein Test sichert das ab.

**Deinstallieren**

```bash
# Fedora
sudo rpm -e dumango-browser
# Debian und Ubuntu
sudo apt remove dumango-browser
```

Das entfernt nur das Programm. Dein Profil mit allen Daten bleibt erhalten.

### Windows

Für Windows 10 und 11 (64 Bit) gibt es ab 2026.48.174 einen Installer: `dumango-browser-<Version>-win64.exe` aus den
[Releases](https://git.dumango.com/msdong/Dumango_Browser/releases) herunterladen und starten. Er installiert nach
`C:\Program Files\Dumango Browser`, legt Verknüpfungen im Startmenü und auf dem Desktop an und meldet den Browser bei
Windows an, sodass er sich unter Einstellungen → Allgemein → „Standardbrowser“ als Standardbrowser festlegen lässt.
Updates holt sich der Browser danach selbst, immer den Windows-Installer, während Linux-Rechner ihr RPM oder .deb
bekommen. Das Profil mit Lesezeichen, Passwörtern und Verlauf liegt in `%LOCALAPPDATA%\Ladybird` und
`%APPDATA%\Ladybird` und bleibt bei Updates und beim Deinstallieren erhalten; Passwörter, Passkeys und Cookies sind
dort mit DPAPI verschlüsselt.

Seiten laufen in einer Sandbox: Der Seitenprozess hat niedrige Integrität, ein eingeschränktes Token, das die Dateien
des Benutzers nicht lesen kann, keine Rechte, keine Kindprozesse und steckt in einem Job ohne Zwischenablage und fremde
Fenster. Der erste Start nach einer Installation und nach dem Hochfahren kann über eine Minute dauern, weil Windows
Defender jede der noch nicht signierten Programmdateien prüft; ein kleines Fenster „Dumango Browser wird gestartet …“
zeigt das sofort an und schließt sich, sobald der Browser da ist.

Selbst bauen: Visual Studio 2022 Build Tools, LLVM (clang-cl), CMake, Ninja, Python 3, Git, Rust und NSIS installieren,
dann in der Entwickler-Eingabeaufforderung (x64) `cmake --preset Release -B Build\release -DCMAKE_C_COMPILER=clang-cl
-DCMAKE_CXX_COMPILER=clang-cl` und `ninja -C Build\release` ausführen, für den Installer danach
`python Meta\package-windows.py --build Build\release --version <Version> --output dumango-browser-<Version>-win64.exe`.

Das Banking-Fenster gibt es auch unter Windows (Menü → „Banking-Fenster öffnen“ oder der eigene Eintrag im Startmenü).
Der Installer zeigt auf der Seite „Datenschutz“, welche Verbindungen der Browser von sich aus aufbaut (Update-Prüfung,
Filter- und Schutzlisten), und lässt sie für neue Profile ausschalten; ändern lässt sich das jederzeit unter
Einstellungen → Datenschutz und Sicherheit → Automatische Verbindungen.
Der Installer ist noch nicht signiert, daher zeigt Windows beim Installieren „Unbekannter Herausgeber“; die Prüfsumme
`.sha256` und die Signatur `.asc` neben dem Installer belegen, dass er unverändert ist.

## Mitmachen

Fehlerberichte und Verbesserungen sind willkommen:

- **Fehler melden:** [Issues auf Codeberg](https://codeberg.org/msdong/Dumango_Browser/issues)
- **Quellcode:** [git.dumango.com](https://git.dumango.com/msdong/Dumango_Browser), gespiegelt nach [Codeberg](https://codeberg.org/msdong/Dumango_Browser)
- **Code beitragen:** Pull Requests auf Codeberg

Fehler, die auch das Original betreffen, gehören zusätzlich zu [Ladybird](https://github.com/LadybirdBrowser/ladybird).

## Lizenz und Herkunft

Dumango Browser ist ein Fork von **Ladybird** und steht wie das Original unter der [BSD-2-Clause-Lizenz](LICENSE). Alle Urheberrechtshinweise der Ladybird- und SerenityOS-Entwickler bleiben erhalten. Ein großer Dank an das Ladybird-Team für die großartige Grundlage.

„Ladybird“ ist ein Name der Ladybird Browser Initiative. Dumango Browser ist ein unabhängiges Projekt und steht in keiner Verbindung zur Ladybird Browser Initiative.
