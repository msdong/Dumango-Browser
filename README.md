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
  Lizenz: <a href="LICENSE">BSD-2-Clause</a> · Plattform: Linux und Windows · Basis: Ladybird
</p>

---

> [!IMPORTANT]
> **Dumango Browser ist ein Fork von [Ladybird](https://github.com/LadybirdBrowser/ladybird).** Er basiert auf dem Quellcode des Ladybird-Projekts, wird aber unabhängig weiterentwickelt und ist kein offizielles Produkt der Ladybird Browser Initiative. Dumango Browser ist vollständig Open Source unter der BSD-2-Clause-Lizenz.

## Was ist Dumango Browser?

Dumango Browser ist ein **moderner Fork von [Ladybird](https://ladybird.org)**, dem wirklich unabhängigen Webbrowser mit eigener, an Webstandards orientierter Engine. Dumango Browser übernimmt die Engine und die Multiprozess-Architektur von Ladybird und ergänzt sie um Funktionen für den Alltag: Leseansicht, Nur-HTTPS-Modus, einen besseren Inhaltsblocker, ein modernes Lesezeichen-Menü und eine vollständig deutsche Oberfläche.

Dumango Browser ist **vollständig Open Source**. Der gesamte Quellcode, alle Ressourcen und das Build-System liegen in diesem Repository, es gibt keine proprietären Bestandteile und keine Telemetrie.

> [!NOTE]
> Dumango Browser ist im **Beta**-Stadium. Wie Ladybird ist er noch in Entwicklung; rechne mit Fehlern und fehlenden Funktionen.

## Installieren

Fertige Pakete gibt es für Fedora, Ubuntu und Windows. Du musst nichts selbst bauen: Datei herunterladen, öffnen,
fertig. Alle Dateien liegen auf der Seite **[Neueste Version herunterladen](https://git.dumango.com/msdong/Dumango_Browser/releases/latest)**
(Spiegel: [Codeberg](https://codeberg.org/msdong/Dumango_Browser/releases/latest)). Dort weiter unten die passende
Datei anklicken:

- **Fedora 45 oder neuer:** `dumango-browser-<Version>-1.fc45.x86_64.rpm`
- **Ubuntu 26.04 oder neuer, Linux Mint 23 oder neuer:** `dumango-browser_<Version>-1~ubuntu26.04_amd64.deb`
- **Windows 10 oder 11 (64 Bit):** `dumango-browser-<Version>-win64.exe`

Die Dateien mit `.sha256` und `.asc` am Ende brauchst du nicht; sie dienen nur zur Prüfung, dass der Download
unverändert ist.

### Fedora

1. Die `.rpm`-Datei herunterladen. Sie landet im Ordner **Downloads**.
2. Doppelt auf die Datei klicken. Es öffnet sich **Software**; dort auf **Installieren** klicken und dein Passwort
   eingeben.

Lieber im Terminal? Ein Terminal öffnen und eingeben (danach nach deinem Passwort gefragt):

```bash
sudo dnf install ~/Downloads/dumango-browser-*.rpm
```

### Ubuntu und Linux Mint

1. Die `.deb`-Datei herunterladen. Sie landet im Ordner **Downloads**.
2. Doppelt auf die Datei klicken. Es öffnet sich das **App-Zentrum** (Ubuntu) bzw. die **Paketinstallation**
   (Linux Mint); dort auf **Installieren** klicken und dein Passwort eingeben.

Lieber im Terminal? Ein Terminal öffnen und eingeben:

```bash
sudo apt install ~/Downloads/dumango-browser_*_amd64.deb
```

Liegen mehrere Versionen im Ordner Downloads, vorher die alten löschen, sonst weiß das Terminal nicht, welche gemeint
ist.

### Windows

1. Die `.exe`-Datei herunterladen und doppelt anklicken.
2. Windows zeigt wahrscheinlich „Der Computer wurde durch Windows geschützt“, weil der Installer noch nicht signiert
   ist. Auf **Weitere Informationen** und dann auf **Trotzdem ausführen** klicken.
3. Die Frage, ob die App Änderungen vornehmen darf, mit **Ja** beantworten und dem Installer mit **Weiter** folgen.

Der erste Start kann über eine Minute dauern, weil Windows Defender die neuen Programmdateien prüft; ein kleines
Fenster „Dumango Browser wird gestartet …“ zeigt das an.

**Code signing policy:** Die kostenlose Signierung des Windows-Installers über die SignPath Foundation wird gerade beantragt.
Wie signierte Releases entstehen, wer sie freigibt und welche Verbindungen der Browser aufbaut, steht in der
[Code signing policy](Documentation/CodeSigningPolicy.md).

### Danach

Dumango Browser steht im Anwendungsmenü bzw. im Startmenü. Updates holt er sich selbst: Menü → „Nach Updates
suchen…“ → „Jetzt installieren“. Lesezeichen, Passwörter und Einstellungen bleiben dabei erhalten.

Zum Entfernen unter Fedora `sudo dnf remove dumango-browser`, unter Ubuntu und Linux Mint
`sudo apt remove dumango-browser`, unter Windows Einstellungen → Apps → „Dumango Browser“ → Deinstallieren. Dein Profil
mit allen Daten bleibt dabei erhalten.

## Verbesserungen gegenüber Ladybird

### Neue Funktionen

Nach Bereichen gruppiert, jeder Bereich in eigener Farbe.

> [!IMPORTANT]
> **Sicherheit und Datenschutz**
>
> - **Banking-Fenster**: Ein eigenes, abgeschottetes Profil fürs Onlinebanking mit grünem Rahmen: nur HTTPS, keine Erweiterungen, kein Verlauf, Cookies nur im Arbeitsspeicher, jede Website in einem eigenen Prozess. Unter Windows mit eigenem Startmenü-Eintrag und vollständiger Sandbox. Beim Aufruf einer Bank im normalen Fenster fragt der Browser, ob die Seite im Banking-Fenster, in einem privaten Fenster oder im Tab öffnen soll.
> - **Hinweis auf das Banking-Fenster**: Öffnest du eine Bank oder einen Bezahldienst im normalen Tab, bietet eine Leiste das Banking-Fenster an; die Erkennung läuft nur auf dem Gerät.
> - **Bankseiten erkennen**: 145 Banken, Zahlungsdienste, Krypto-Börsen und ELSTER sowie Sparkassen und Volksbanken; nachgemachte Adressen gelten nicht als Bank, der Dialog warnt vor ihnen.
> - **Nur HTTPS**: Standardmäßig an; vor einer unverschlüsselten Seite fragt der Browser nach; die Hinweisseite sagt, ob die Website über HTTPS gar nicht antwortet oder mit einem nicht vertrauenswürdigen Zertifikat, und ein im Verbindungsaufbau abgebrochener Versuch wird einmal wiederholt.
> - **Schutz vor Phishing und Schadsoftware**: Bekannte Adressen (Phishing.Database, OpenPhish, URLhaus) werden lokal geprüft und geblockt, auch nach Weiterleitungen; die Listen kommen mit dem Browser, sodass schon der erste Start geschützt ist, und die Einstellungen warnen vor veralteten Listen. Dazu eine kostenlose Online-Prüfung bei Quad9 ohne Schlüssel und Konto, bei der nur der Name der Website das Gerät verlässt (abschaltbar); das Banking-Fenster prüft so jede Weiterleitung, bevor es ihr folgt, und öffnet eine Seite ohne Antwort der Prüfung nur nach Rückfrage. Fällt eine Quelle oder ein Prüfserver aus, springen Ersatzserver ein, und eine verdächtig kleine neue Liste ersetzt die bisherige nicht. Optional zusätzlich Google Safe Browsing mit eigenem Schlüssel.
> - **Geschützte Browser-Seiten**: Websites öffnen weder die Einstellungen noch ganze Seiten aus `data:`-Adressen; die Adressleiste zeigt keine Zugangsdaten in Adressen.
> - **Sichere Download-Namen**: Täuschende Steuerzeichen und unter Windows verbotene Namen werden entfernt; Downloads tragen die Mark of the Web. Dateinamen, die ein Server in alter Zeichenkodierung schickt, behalten wie in Firefox ihre Umlaute.
> - **Passwortmanager**: Speichert und füllt Anmeldungen, nur auf HTTPS und in sichtbare Felder, verschlüsselt im Profil, optional mit Master-Passwort (Argon2id); erzeugt sichere Passwörter und speichert ein vorgeschlagenes beim Absenden selbst, Export und Import auch als Bitwarden-Datei. Die Auswahlliste erscheint nur nach deinem Klick ins Feld. Wie in Brave fragt es nach der Anmeldung, ob Benutzername und Passwort gespeichert oder aktualisiert werden sollen, beides lässt sich vorher korrigieren; „Später“ legt die Frage hinter einen Schlüssel in der Adressleiste. Auch Anmeldungen per Skript ohne Formular werden erkannt, ebenso Formulare von Angular, React und Vue, in Shadow DOM, in Frames derselben Herkunft und Anmeldungen in Schritten.
> - **Entsperrdauer**: Du wählst, wie lange die Passwörter entsperrt bleiben; Bildschirmsperre und Standby sperren sofort, unter Linux geht das Entsperren auch per Fingerabdruck.
> - **Passwörter auf Datenlecks prüfen**: Auf Wunsch über Have I Been Pwned; dabei verlassen nur 5 Zeichen einer Prüfsumme das Gerät.
> - **Passkeys und Sicherheitsschlüssel**: Passkeys verschlüsselt im Profil, auch direkt im Anmeldefeld angeboten; YubiKey und andere FIDO-Schlüssel mit PIN-Abfrage auf jeder Website. Abbrechen per `AbortSignal`, die Signal-Methoden von WebAuthn und die JSON-Hilfen nach dem Standard.
> - **Inhaltsblocker**: ab dem ersten Start an; EasyList und die Listen von uBlock Origin mit Scriptlets, Platzhaltern und prozeduralen Filtern, die auch große Seiten nicht ausbremsen; `$removeparam`-Regeln entfernen wie bei uBlock Origin Tracking-Parameter aus Seitenaufrufen, Rahmen und Bildern; „Element blockieren…“ blendet Elemente dauerhaft aus, ein Zähler zeigt, was blockiert wurde.
> - **Cookie-Banner automatisch ablehnen**: Mit den eingebauten Regeln von Consent-O-Matic für über 200 Anbieter, ohne Nachladen.
> - **Einstellungen pro Website**: JavaScript, Cookies, Pop-ups, Benachrichtigungen, Standort, Kamera, Mikrofon, Wiedergabe und Dunkelmodus je Website, direkt im Website-Menü.
> - **Eigener Standort**: Websites mit erlaubtem Standort bekommen auf Wunsch einen selbst festgelegten, genauen Ort, auch auf Rechnern ohne GPS. Er bleibt auf dem Gerät.
> - **Kamera und Bildschirmfreigabe**: Nur mit Erlaubnis, mit Symbol im Tab, jederzeit widerrufbar; Bildschirmfreigabe nur nach Klick und jedes Mal mit Rückfrage. Seiten können den Stand über `navigator.permissions.query` abfragen (auch `push` und `display-capture`). Videoanrufe mit VP8 und VP9.
> - **Website-Daten verwalten und beim Beenden löschen**: Cookies und Speicher je Website ansehen und löschen; auf Wunsch löscht der Browser beim Beenden Cookies, Cache und Verlauf, mit Ausnahmen je Website.
> - **Verbindungssicherheit und Zertifikate**: Das Website-Menü zeigt Zertifikatsdetails; Certificate Transparency wie in Chrome; das veraltete Schlüsselverfahren DHE wird wie in Firefox nicht mehr angeboten; widerrufene Zertifikate erkennt Dumango wie Firefox über Mozillas signierte CRLite-Filter, ohne einer Stelle zu verraten, welche Seiten man besucht; Geräten im Heimnetz lässt sich gezielt vertrauen.
> - **Schutz vor Fingerprinting und Tracking**: Rauschen für Canvas, WebGL und Audio, Global Privacy Control, Tracking-Parameter werden aus Links entfernt, Speicher eingebetteter Websites ist pro Website getrennt; eine eingebettete Website (etwa ein Login oder Kommentarfeld) bekommt ihre eigenen Cookies nur, wenn du es ihr über die Storage Access API erlaubst, für 30 Tage oder bis zum Beenden. Wie in Firefox bekommt ein Anmeldedienst (etwa Microsoft für Teams und SharePoint), bei dem du dich gerade angemeldet hast und der dich zur Website zurückschickt, dort automatisch seine Cookies, nur für diese eine Website. Das gilt auch für eine stille Anmeldung ohne Klick, wenn du dich bei dem Anbieter in den letzten 45 Tagen selbst angemeldet hast.
> - **WebRTC-IP-Schutz**: Seiten ohne Kamera- oder Mikrofonfreigabe sehen statt lokaler Adressen zufällige mDNS-Namen, auch nicht als Bezugsadresse (`raddr`) anderer Kandidaten, und WebRTC nutzt für sie nur die Verbindung der Standardroute, hinter einem VPN also den Tunnel. Wer auch die öffentliche Adresse aus WebRTC heraushalten will, schaltet in den Einstellungen unter Datenschutz den strengen WebRTC-IP-Schutz ein: Dann laufen diese Verbindungen nur über Relay-Server (TURN).
> - **Cookies verschlüsselt**: Die Werte der Cookies liegen mit AES-256-GCM versiegelt im Profil.
> - **Privates Fenster**: Alles nur im Arbeitsspeicher, nur HTTPS, kein Verlauf; mit dem letzten privaten Fenster endet die private Sitzung samt geschlossenen Tabs, Download-Liste, Pop-up-Ausnahmen, Cookies und Website-Daten. Service Worker laufen auch privat, nur im Arbeitsspeicher und ohne Push. Die Neuer-Tab-Seite zeigt keine häufig besuchten Seiten aus dem normalen Verlauf. Gespeicherte Anmeldungen und Adressen lassen sich privat auswählen (abschaltbar), ohne Spuren im Profil.
> - **Synchronisierung**: Lesezeichen, Passwörter, Einstellungen und Leseliste Ende-zu-Ende verschlüsselt über einen Ordner oder WebDAV, ohne Konto und ohne Dumango-Server.
> - **DNS über HTTPS**: Cloudflare, Quad9, Mullvad, ein eigener Server oder ein DNS-Server im Heimnetz wie Pi-hole.

> [!TIP]
> **Oberfläche und Bedienung**
>
> - **Neuer Tab**: Uhr, Suchfeld, Favoriten mit aktuellen Logos, Statistik des Inhaltsblockers, Wetter (Open-Meteo) und eine Karte für Videoanrufe mit Jitsi Meet; jeder Bereich lässt sich ausblenden.
> - **Leisten wie bei Brave**: Home-Knopf, Lesezeichenleiste mit Favicons, kompakte Tabs, Menüknopf mit Dumango-Zeichen.
> - **Schriften wie bei Brave**: Unter Linux erscheinen Seiten ohne eigene Schrift und `serif`/`sans-serif` wie in Brave und Chrome in Times New Roman und Arial bzw. deren metrisch gleichen Systemschriften (Liberation Serif und Sans), Größen 16 px und 13 px für Festbreite; unter Windows Times New Roman, Arial und Consolas. Unter Einstellungen › Darstellung › Schriften lassen sich wie in Brave Schriftgröße, Standard-, Serifen-, serifenlose und Festbreitenschrift sowie die Größe der Festbreitenschrift wählen, mit Vorschau; offene Seiten übernehmen das sofort. Es werden nur Systemschriften genutzt.
> - **Moderne Dialoge und Karten**: Berechtigungsanfragen, Website-Meldungen (`alert`, `confirm`, `prompt`), Passkeys, Updates, Fehler- und Absturzseiten sowie alle Dialoge der Einstellungen im einheitlichen Stil, hell und dunkel: kleines Abschnittssymbol, nur so hoch wie nötig, Rückfrage vor „Alle entfernen“.
> - **Downloads**: about:downloads mit kompakten Zeilen nach Tagen gruppiert, Dateityp- und Status-Symbolen in hell und dunkel, Suche (auch mit / oder Strg+F), Fortschritt, Geschwindigkeit und Restzeit; wie bei Chrome und Brave ohne Seitenblättern: die Liste lädt beim Scrollen weiter und bleibt auch mit Tausenden Einträgen schnell; der Download-Verlauf bleibt wie bei Brave über Neustarts und Updates erhalten (private Fenster und Banking-Fenster speichern nichts, „Browserdaten löschen“ entfernt ihn); eigener Einstellungsbereich für den Speicherort. Das Download-Fenster in der Symbolleiste zeigt die letzten 30 Downloads der Sitzung in einer Liste, die selbst scrollt.
> - **Geordnete Einstellungen**: Feste Reihenfolge, farbige Symbole, kurze Beschreibung zu jeder Einstellung, mit Suche.
> - **Tabs**: Tabgruppen, zuletzt geschlossene Tabs im Verlauf-Menü, schneller Start mit angehefteten Tabs (im Hintergrund nur bei genug Arbeitsspeicher, auch im Speichersparmodus „Maximal“), Wiederherstellen nach einem Absturz. Wie in Firefox wartet die Oberfläche nie auf das Anlegen einer Seite: Wer schnell durch noch nicht geladene Tabs klickt, sieht sofort den gewählten Tab hervorgehoben, geladen wird nur der Tab, bei dem man stehen bleibt, und schon beim Zeigen auf einen Tab startet der Netzwerkprozess seiner Website.
> - **Speichersparmodus**: Entlädt lange nicht angesehene Tabs in vier Stufen wie bei Chrome, bei Speichermangel zuletzt auch angeheftete Tabs (in „Maximal“ nach 1 Std.); Tabs mit Ton, Downloads oder Eingaben bleiben geladen; Bilder und CSS-Hintergrundbilder, die weit aus dem sichtbaren Bereich gescrollt sind, gibt der Browser wie Firefox und Chrome frei und dekodiert sie im Hintergrund neu, bevor sie wieder ins Bild kommen, sodass endlose Feeds wie LinkedIn oder Facebook nicht immer weiter wachsen; wie bei Brave darf ein Tab höchstens 4 GB belegen (erreicht er die Grenze, lädt er einmal von selbst neu), und ein versteckter Tab, der dauerhaft einen Prozessorkern auslastet, wird entladen, auch wenn er nie fertig lädt; Tabs, die geladen bleiben müssen, weil sie Eingaben enthalten oder Benachrichtigungen zeigen dürfen (etwa Webmail), werden stattdessen auf etwa ein Zehntel eines Kerns gebremst, bis man sie wieder ansieht; Klicks bleiben in jedem Tab verlässlich, auch wenn das Loslassen einer Maustaste die Seite nie erreicht (Tabwechsel, Pop-up, Kontextmenü), und eine schnelle Prüfung per HTTP/2-PING erkennt lange ruhende, tote Verbindungen, sodass ein Klick nicht hängen bleibt. Freigegebener Speicher geht nach einer Sekunde wirklich ans System zurück, und der Compositor gibt Schrift-Caches und ungenutzte GPU-Puffer frei, wenn er eine Minute nichts zeichnet; Compositor und Fensterprozess geben dann auch den freien Speicher von Qt, Skia und Grafiktreiber ans System zurück, sodass auch lange Sitzungen schlank bleiben. Skripte, die lange ohne Pause Listen, Video-, Audio-, object- oder details-Elemente außerhalb des Dokuments aufbauen, halten deren Speicher nicht mehr bis zum Ende fest, und der Netzwerkprozess wächst nicht mehr mit jeder besuchten Seite. Freier Speicher geht auch dann ans System zurück, wenn er zwischen noch benutztem liegt, und alle Tabs teilen sich eine einzige, unveränderbare Fassung der Filterlisten.
> - **Verbindungen bleiben offen**: Wie in Firefox und Chrome teilen sich alle Tabs einer Website einen Verbindungspool, getrennt nach Website und nie zwischen privaten und normalen Fenstern; wer eine Seite erneut öffnet, wartet nicht auf einen neuen TLS-Verbindungsaufbau (Antwortbeginn im Mittel etwa 45 statt 120 ms), und kein Tab muss auf Verbindungen eines anderen warten.
> - **Zurück ohne Wartezeit**: Die zuletzt verlassenen Seiten erscheinen beim Zurückgehen sofort.
> - **Tippen ohne Verzögerung**: Ein Tastendruck erscheint, sobald die Seite ihn gezeichnet hat, statt erst beim nächsten Bildschirmtakt. Rechtschreibmarkierungen, Schatten von Eingabefeldern und scroll-gesteuerte Animationen kosten pro Taste kaum noch Zeit; auf chatgpt.com sinkt die Verzögerung von 45 auf 21 ms (Firefox in derselben Messung: 38 ms), und Seiten mit solchen Animationen zeichnen im Leerlauf nicht mehr 60-mal pro Sekunde neu.
> - **Profile**: Eigene Profile mit Name und Farbe, gelöschte lassen sich wiederherstellen.
> - **Automatische Wiedergabe**: Videos und Ton starten erst nach einem Klick in die Seite, mit Ausnahmen je Website.
> - **Deutsche Oberfläche**: Menüs, Dialoge, Einstellungen, interne Seiten, Formulare und Datumsangaben auf Deutsch, mit Silbentrennung.
> - **Daten übernehmen**: Lesezeichen, Verlauf und Passwörter aus Firefox, Chrome, Brave und Opera.
> - **Erweiterungen**: Erweiterungen aus dem Chrome Web Store (über ihren Link oder die Leiste „Zu Dumango hinzufügen“ auf der Store-Seite), nur mit gültiger Store-Signatur und Prüfsumme (auch ältere Erweiterungen wie Google Übersetzer oder Adblock Plus), mit automatischen Updates, die bei neuen Rechten auf Zustimmung warten; Rechtsklick-Menü an ihren Symbolen wie in Brave (Optionen, Anheften, Deaktivieren, Entfernen). Dazu Firefox- und Chrome-Erweiterungen aus einer Datei, mit eigenem Prozess für ihre Hintergrundseite und nur mit den Rechten, die sie hat; Manifest-V3-Hintergrund mit `importScripts()`, Skripte in der Seitenwelt, echte Benachrichtigungen unter Linux und Windows, optionale Rechte nur nach Rückfrage (jederzeit wieder entziehbar) und Pop-ups in der Größe ihres Inhalts. Puzzle-Menü in der Leiste zum Öffnen und Anheften (angeheftete Symbole, die nicht neben eine lesbare Adressleiste passen, rücken wie in Brave ins Menü), entpackte Ordner für Entwickler mit „Neu laden“, signierte CRX-Dateien werden geprüft und behalten ihre Chrome-Kennung. Filterregeln (`declarativeNetRequest`) wie in Chrome, sodass uBlock Origin Lite und andere Filter-Erweiterungen Werbung und Tracker blockieren, in einer gemeinsamen, auf der Platte zwischengespeicherten Tabelle ohne Startverzögerung; nie in privaten Fenstern oder im Banking-Fenster.
> - **Websites als Apps**: Web-Apps lassen sich installieren und öffnen in einem eigenen Fenster.

> [!NOTE]
> **Lesen und Lesezeichen**
>
> - **Leseansicht und Leseliste**: Artikel in ruhiger Typografie, hell, sepia oder dunkel; die Leseliste speichert sie zum Lesen ohne Internet.
> - **Lesezeichen**: Durchsuchbares Lesezeichen-Menü, Ordnen per Maus, doppelte Lesezeichen zusammenführen.
> - **PDF im Tab**: Eingebauter Betrachter (pdf.js) zum Blättern, Suchen, Markieren und Unterschreiben.
> - **Drucken mit Vorschau**: Die Seite so, wie sie gedruckt wird, zum Drucker oder als PDF.
> - **Seiten übersetzen und Rechtschreibung unter Linux**: Lokal mit Bergamot und den Wörterbüchern des Systems, nichts verlässt den Rechner.
> - **Kleine Helfer**: Screenshots, QR-Code für die Seite, Rechner und Einheiten in der Adressleiste, Adressen ausfüllen.

> [!NOTE]
> **Webplattform**
>
> - **Service Worker**: Web-Apps laufen offline, mit Cache Storage, Navigation Preload (alle WPT-Tests bestanden, auch bei abgebrochenem Inhalt, Weiterleitungen ohne Ziel und Resource Timing), Push-Nachrichten und Benachrichtigungen (sind Push-Nachrichten ausgeschaltet und möchte eine Seite, die benachrichtigen darf, sie abonnieren, fragt der Browser, ob er sie einschalten soll); Nachrichten zwischen Seite und Worker kommen als `ExtendableMessageEvent` an, Fenster sind `WindowClient`-Objekte mit `navigate()` und `focus()`; Antworten des Workers kommen gestreamt an, so dass Server-Sent Events, Long Polling und große Downloads durch den Worker funktionieren. Eingebettete Seiten anderer Websites bekommen wie in Firefox, Chrome und Brave eigene Service Worker, getrennt pro einbettender Website und ohne Zugriff auf deren Daten. Geprüft mit den Web Platform Tests und großen Websites. Auch Caches von mehreren hundert Megabyte, wie sie Teams oder ChatGPT anlegen, öffnen sich, ohne den Browser aufzuhalten: Tabs scrollen und reagieren dabei weiter.
> - **WebRTC**: `RTCRtpSender.getCapabilities()` und `RTCRtpReceiver.getCapabilities()` nennen die unterstützten Codecs; Datenkanäle haben einen `RTCSctpTransport` mit `maxMessageSize` und Zustandsereignissen, sodass Web-Apps wie Threema Web ihre Verbindung an WebRTC übergeben können; neue Datenkanäle kennen ihre `id` sofort nach RFC 8832; TURN-Server gehen auch über TCP und TLS (`turn:…?transport=tcp`, `turns:`), wenn ein Netz kein UDP durchlässt; `localDescription` enthält nach dem Sammeln alle ICE-Kandidaten und `a=end-of-candidates`, sodass auch Apps ohne Trickle ICE verbinden, jeder Kandidat nennt seinen Medienabschnitt (`sdpMid`), und `RTCIceCandidate` zeigt Typ, Protokoll, Adresse, Port und Priorität aus der Kandidatenzeile.
> - **Aufgaben nach Priorität**: `scheduler.postTask()` mit den Prioritäten user-blocking, user-visible und background, Verzögerung und Abbruch über `AbortSignal`, und `scheduler.yield()`, mit dem lange Skripte dem Browser zwischendurch Zeit für Eingaben und Darstellung lassen, in Seiten und Workern. Mit `TaskController` und `TaskSignal` lässt sich die Priorität wartender Aufgaben nachträglich ändern.
> - **Aufnehmen, Bildexport und Formulare**: `MediaRecorder` nimmt Mikrofon, Kamera, Bildschirmfreigabe und Web Audio als WebM auf (Opus, mit Video VP8), mit Zeitscheiben, Pause und Fortsetzen; Canvas speichert auch WebP (`toDataURL`, `toBlob`, `convertToBlob`, verlustfrei oder mit Qualitätsstufe), halbtransparente Pixel landen in PNG-Dateien in ihrer echten Farbe statt abgedunkelt; Handyfotos im JPEG-Format stehen richtig herum, weil die EXIF-Ausrichtung beachtet wird; `:in-range` und `:out-of-range` für Zahlen-, Datums- und Schiebefelder; `navigator.storage.persist()` hält die Daten einer Website dauerhaft; `canvas.captureStream()` filmt eine Canvas als Videospur für `<video>`, `MediaRecorder` und WebRTC; `navigator.getBattery()` zeigt jeder Seite einen vollen Akku am Netz, damit der Akku nicht zum Wiedererkennen taugt.
> - **WebCodecs (erste Bausteine)**: `VideoFrame` aus Bildern, Canvas, `ImageBitmap`, Videos oder rohen Pixeln in allen 23 Pixelformaten des Standards (I420 bis 12 Bit mit Alpha, NV12, RGBA, BGRA …), mit Ausschnitt, Anzeigegröße, Drehung und Spiegelung; `copyTo()` gibt die Ebenen im eigenen Layout oder als RGB aus, auch in Display P3; Frames lassen sich mit `drawImage()` zeichnen und mit `createImageBitmap()` in ein `ImageBitmap` umwandeln. `AudioData` für rohe Audiodaten in allen acht Sample-Formaten mit Umwandlung beim Kopieren. Frames, Audiodaten und kodierte Chunks lassen sich per `postMessage()` an Worker schicken oder übergeben. Dazu `EncodedVideoChunk`, `EncodedAudioChunk` und `VideoColorSpace`. 853 von 856 WPT-Prüfungen bestanden. Neu: `VideoDecoder` und `AudioDecoder` dekodieren VP8, VP9, AV1, H.264, AAC, MP3, Opus, Vorbis, FLAC und PCM im abgeschotteten Mediendienst, mit Niedriglatenz-Modus (`optimizeForLatency`) und den Fehlerfällen des Standards; VP8, VP9 und AV1 bestehen alle codecspezifischen WPT-Prüfungen. Neu: `ImageDecoder` dekodiert PNG, APNG, JPEG, GIF, WebP, AVIF, JPEG XL, BMP und ICO per Skript aus einem Puffer oder einem `ReadableStream` in `VideoFrame`s, Animationen Bild für Bild mit Zeitstempeln, alles im abgeschotteten Bild-Prozess. Neu: `VideoEncoder` und `AudioEncoder` kodieren Frames zu VP8 und VP9 und Audiodaten zu Opus, mit Bitrate, Schlüsselbildern und den Opus-Optionen, ebenfalls im abgeschotteten Mediendienst; alle Encoder-WPT-Prüfungen bestanden.
> - **mask-border (CSS Masking)**: ein Neun-Teile-Bild wie bei `border-image` maskiert Elemente samt Inhalt, mit `fill`, Überstand, Wiederholung und Luminanz-Modus; der `mask`-Kurzwert setzt es zurück.
> - **View Transitions (innerhalb einer Seite)**: `document.startViewTransition()` ist für Seiten eingeschaltet, auch in der Form `startViewTransition({ update, types })`. Benannte Elemente wandern und wachsen von der alten zur neuen Stelle, alte Ansichten blenden aus und neue ein, auch auf gescrollten Seiten. Seiten können über `::view-transition-group()`, `-old()` und `-new()` Dauer, Verzögerung, Kurve, Richtung und eigene `@keyframes` für Deckkraft, Verschieben und Skalieren festlegen oder die Animation mit `animation: none` abschalten. Drehungen und `mix-blend-mode: plus-lighter` folgen.
> - **View Transitions zwischen Seiten**: Seiten mit `@view-transition { navigation: auto }` bekommen beim Wechsel zu einer anderen Seite derselben Herkunft einen Übergang: Die alte Seite wird aufgenommen, die neue spielt den Übergang ab. Dazu gibt es die Ereignisse `pageswap` (mit `activation`) und `pagereveal`, `CSSViewTransitionRule` sowie die Selektoren `:active-view-transition` und `:active-view-transition-type()`, mit denen Seiten je nach Art des Übergangs anders animieren. Vor und Zurück über die Browser-Knöpfe, fremde Seiten und Navigationen, die über eine Weiterleitung zu einer fremden Herkunft liefen, bekommen keinen Übergang.
> - **Lauftexte (`<marquee>`)**: Das alte, auf vielen Seiten noch genutzte Element bewegt sich mit allen Attributen des HTML-Standards (`behavior`, `direction`, `loop`, `scrollamount`, `scrolldelay`, `truespeed`) und `start()`/`stop()`. Die Bewegung läuft im Compositor-Prozess und bleibt flüssig, auch wenn Skripte die Seite beschäftigen.
> - **Bildschirm bleibt an**: `navigator.wakeLock` hält den Bildschirm wach, solange die Seite sichtbar ist (etwa für Rezepte oder Präsentationen); läuft ein Video, bleibt der Bildschirm an, und solange eine Seite Ton abspielt, geht der Rechner nicht in den Ruhezustand, unter Linux und Windows.
> - **Flüssig auf großen Seiten**: Fragen Seiten wie Facebook ständig ab, wo ein Element gerade steht, erledigt Dumango dabei nur, was die Antwort braucht; was erst das nächste Bild braucht, wartet bis dorthin.
> - **Bedienbar bei ausgelasteter Festplatte**: Was Seiten speichern (Webspeicher, Caches, Cookies, Dateien, Downloads), schreibt ein eigener Thread; Klicks, Neuladen und Schließen warten nicht auf die Festplatte, und beim Beenden wird alles Ausstehende noch gespeichert.
> - **Schnelleres JavaScript**: Private Felder und Methoden (`#x`) laufen im JIT so schnell wie normale Eigenschaften; JetStream raytrace mit privaten Feldern braucht 59 % weniger Zeit, reguläre Ausdrücke (OfflineAssembler) 37 % weniger, Promise-Ketten (doxbee-promise) 28 % weniger, Promises, die mit anderen Promises aufgelöst werden, weitere 21 % weniger, async-Generatoren (`for await`) 8 % weniger, und Promise-Jobs in Webseiten kosten nur noch die Hälfte (doxbee-promise im Browser 2,1-mal so schnell); viele neue Dokumente (`DOMParser`) und Textersetzungen in Vorlagen mit Zeichen außerhalb von Latin-1 sind schneller; `putImageData()` auf kleinen Canvas-Flächen ist dreimal so schnell; Aufrufe von Emscripten-WebAssembly-Exporten aus JavaScript sind deutlich schneller (JetStream richards-wasm +35 %), und `getImageData()` direkt nach `putImageData()` braucht bei deckenden Canvas-Flächen keinen Umweg über den Compositor mehr; eine Canvas, die direkt nach dem Browserstart ausgelesen wird, liefert ihre echten Pixel statt leerer; `await` setzt async-Funktionen direkt fort (async-fs im Browser +77 %, doxbee-async +30 %), Aufrufe aus JavaScript in kompiliertes WebAssembly springen ohne Umweg über den Interpreter direkt in den Code (richards-wasm weitere +40 %), und die RPM-Pakete werden mit Link-Time- und profilgesteuerter Optimierung gebaut (JetStream insgesamt +4 %, Speedometer +3 %), die auch den in Rust geschriebenen Teil der Engine umfasst (weitere +12 % und +18 %); `str.match(re)` geht ohne Umweg direkt zum Suchlauf (OfflineAssembler 34 % weniger Zeit), reguläre Ausdrücke überspringen Stellen, an denen kein Treffer beginnen kann (js-tokens 17 % weniger Zeit); Klassen mit Feldern oder privaten Methoden legen diese direkt im Konstruktor-Code an, sodass der JIT sie einbetten kann (raytrace mit privaten Feldern braucht weitere 40 % weniger Zeit, mit öffentlichen 23 %); die Prüfung `#x in obj` ist dank Inline-Cache rund neunmal so schnell, und Microtasks und Promise-Jobs in Webseiten kommen ohne eigene Speicheranforderungen aus; Listen mit Formularfeldern, die per `innerHTML` immer wieder neu aufgebaut werden, werden nicht mehr mit jedem Durchlauf langsamer und halten keinen Speicher mehr fest. `Array.prototype.sort()` ohne Vergleichsfunktion ist rund fünfmal so schnell, ein schon sortiertes oder umgekehrt sortiertes Array braucht nur noch einen Vergleich pro Element, und mit Vergleichsfunktion ruft die Sortierung sie seltener auf. Elemente erzeugen und Attribute setzen (`innerHTML`, `createElement()`, `className`, `setAttribute()`) braucht rund 6 % weniger Befehle. Der Garbage Collector lässt den Speicher nicht mehr bis zur Obergrenze anwachsen: JavaScript mit vielen kurzlebigen Objekten braucht 40 bis 80 % weniger Speicher (raytrace 107 statt 576 MB), raytrace läuft 9 % schneller. Die Suche nach Cookie-Bannern ist rund 15-mal schneller, ebenso Selektor-Abfragen mit langen Listen. Eine Änderung in einem Eintrag einer langen Liste legt nur noch diesen Eintrag neu aus statt der ganzen Liste (bei 3000 Einträgen 16-mal schneller), solange er seine Größe behält. Wie Firefox liefert Dumango die Zwischenzertifikate der CCADB mit, sodass Seiten mit unvollständiger Zertifikatskette, etwa mit der neuen Let's-Encrypt-Kette YR1/YR2, sicher laden. Objekte mit vielen Eigenschaften (Konstruktoren mit über 64 `this.x = …` oder Klassenfeldern) bleiben schnell (JetStream gbemu 3,7-mal, threejs 1,6-mal so schnell, bei vielen solchen Objekten deutlich weniger Speicher), DOM-Getter und -Setter laufen auch in eingebetteten Funktionen direkt aus dem kompilierten Code (`firstChild` 13-mal so schnell), und Objekt-Spread (`{x, ...o}` viermal so schnell) sowie Aufrufe mit `f(...a)` sind schneller. Seit 2026.49.11 stürzen Tabs, etwa bei Facebook, nicht mehr ab, wenn der JIT eine Funktion in eine Schleife einbettet, die eine Closure aufruft, dort aber eine Konstante bekommt, die keine Funktion ist. Seiten, die beim Scrollen ständig ihre Adresse oder Positionen abfragen (etwa Facebook), brauchen weniger Arbeitsspeicher und Rechenzeit. Wiederholte Besuche zeigen Seiten früher an (erster Inhalt bei BBC 25 % früher, bei Spiegel 16 %, seit 2026.49.17 bei BBC noch einmal rund 11 %), gespeicherte Web-Schriften sind schon beim ersten Layout da (erster Inhalt bei Spiegel in der halben Zeit), und Server, die HTTP/3 ankündigen, aber nicht darauf antworten, halten keine Seite mehr zwei Sekunden auf.
> - **Benchmark-Vergleich**: `Meta/browser-benchmarks.py` misst Speedometer, JetStream und MotionMark in Dumango, Firefox und Brave mit frischen Profilen und mehreren Wiederholungen, mit Median und Streuung je Release. Stand 2026.48.187: 46 % von Firefox in Speedometer, 42 % in JetStream, 138 % in MotionMark; Stand 2026.48.201: 43 % in Speedometer, 42 % in JetStream; Stand 2026.49.13: 44 % in Speedometer, 45 % in JetStream.
> - **Popover-Hinweise**: `popover="hint"` (Tooltips und Hinweise) folgt dem aktuellen HTML-Standard: Ein Hinweis schließt keine fremden Menüs mehr, ein Menü in einem Hinweis bleibt offen, und Klicks außerhalb schließen Menüs und Hinweise einheitlich.
> - **Keine Entwicklertools-Fehlalarme**: `console.table()` baut wie in Firefox und Chrome nur für angeschlossene Entwicklertools eine Tabelle; Anti-Devtools-Skripte in Videoplayern halten den Browser deshalb nicht mehr für „Entwicklertools offen“ und springen nicht mehr zur vorigen Seite zurück (etwa filmpalast.to).
> - **Speicher**: IndexedDB und das private Dateisystem OPFS bleiben im Profil, pro Website getrennt.
> - **Interaktive Inhalte in ChatGPT**: Widgets, Schieberegler und Grafiken, die ChatGPT in Antworten erstellt, erscheinen wie in Firefox und Brave. Ein Worker aus einer data:- oder blob:-Adresse startet jetzt auch in einem Rahmen, den der Server per CSP `sandbox` abschottet; ein Worker mit eigener CSP-Sandbox wird weiter blockiert.
> - **Web Locks über Tabs und Worker**: `navigator.locks` gilt wie in Chrome und Firefox für alle Tabs, Rahmen und Worker einer Website gemeinsam, auch über Prozesse hinweg, samt `ifAvailable`, `steal`, Abbruch und `query()`; schließt ein Tab oder endet ein Worker, gibt er seine Sperren frei. Web-Apps wie Notion, die so prüfen, welche Tabs noch offen sind, frieren nicht mehr ein. Private Fenster und andere Websites bleiben getrennt.
> - **Viele Worker**: Wie in Firefox darf eine Website bis zu 512 Worker haben; ein Seitenprozess lässt 64 zugleich laufen, weitere warten, bis einer endet, statt mit einem Fehler abzubrechen.
> - **Grafik in Workern**: `OffscreenCanvas` mit WebGL in Workern läuft auch beim allerersten Start mit einem neuen Profil, wenn der Grafikprozess noch startet.
> - **Schnelle Grafik**: Canvas-Seiten, die oft auslesen, laufen wie in Chrome im Arbeitsspeicher, und `getImageData()` nach `putImageData()` sowie nach `drawImage()` in Originalgröße kommt auch bei halbtransparenten Pixeln ohne Umweg über den Compositor aus (MotionMark Images braucht pro Bild weniger als ein Drittel der früheren Zeit, `putImageData()` rechnet per SSE2/AVX2 und schickt kleine Blöcke direkt im Befehlsstrom); der HTTP-Cache wählt seine Größe selbst.

> [!NOTE]
> **Projekt und Updates**
>
> - **Signierte Updates**: Die Update-Liste ist signiert, Pakete werden geprüft; unter Fedora, Ubuntu, Mint und Windows mit einem Klick installiert. Ist git.dumango.com nicht erreichbar oder bricht der Download ab, holt der Browser Liste und Paket von den Spiegeln auf GitHub und Codeberg, geprüft mit derselben Signatur.
> - **Fehler melden**: „Seite funktioniert nicht…“ speichert einen Bericht lokal, das Feedback-Menü öffnet ein Issue.
> - **Browserkennung wie Chrome**: Weniger Warnungen vor unbekannten Browsern, kleinerer Fingerabdruck; auf Wunsch als Ladybird erkennbar.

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
> - **Renderer-Sandbox unter Windows:** Seiten-Prozesse und der Bilddekoder starten unter Windows mit eingeschränktem Token (keine Rechte, Administratorgruppen nur zum Verweigern) auf niedriger Integritätsstufe, in einem eigenen AppContainer ohne Berechtigungen wie bei Chromium, in einem Job-Objekt ohne eigene Prozesse, Zwischenablage und fremde Fenster, und mit Schutzmaßnahmen gegen Exploits (ASLR erzwungen, keine eingeschleusten DLLs, keine von Renderern geschriebenen DLLs). Damit können sie Dateien und Registry des Benutzers weder ändern noch lesen, weder den Browser noch andere Programme öffnen und weder das Netzwerk noch Dienste des Rechners erreichen: Ein Renderer liest nur die Programm- und Ressourcenordner des Browsers. Ohne diese Abschottung startet kein Renderer. Videodekoder und Medienprozess sind genauso abgeschottet. Netzwerkprozess, Audioprozess, WebRTC-Prozess und Compositor laufen getrennt davon mit eigenem Token ohne Rechte in einem Job ohne Prozesse und Zwischenablage. Der Test `TestWindowsSandbox` prüft diese Prozessgrenzen auf einem echten Windows 11.
> - Automatische Tests prüfen mit jedem Build, dass ein übernommener Renderer unter Linux weder Dateien lesen noch Netzwerk oder Programme erreichen kann, und dass zufällige Nachrichten von Renderern keinen anderen Prozess zum Absturz bringen; dazu gibt es Fuzzer für diese Nachrichten.
> - **Namespaces unter Linux:** Seiten-Prozesse und die Bild- und Videodekoder laufen zusätzlich zu seccomp und Landlock in eigenen User-, PID- und Netzwerk-Namespaces, sehen also keine anderen Prozesse und kein Netzwerk; der Netzwerkprozess bekommt eigene User- und PID-Namespaces. Unter Ubuntu bringt das Paket dafür ein AppArmor-Profil mit.
> - **BrowserAudit geprüft:** Die 431 Tests von browseraudit.com (Same-Origin-Policy, CSP, CORS, Cookies, HSTS, Sandbox, Referrer-Policy) laufen so schnell wie in Firefox; Abweichungen sind dort nur noch veraltete Testerwartungen, die Firefox genauso trifft, und `report-to` der CSP, das Dumango wie Brave bewusst nicht sendet.
> - **Clear-Site-Data:** Websites können mit dem Header `Clear-Site-Data` ihre Cookies, ihren Speicher und ihren Cache im Browser löschen lassen, etwa beim Abmelden, nur über HTTPS.
> - **Dauer-Fuzzing:** 24 Fuzzer prüfen jede Nacht mit AddressSanitizer JavaScript samt optimierendem JIT, den HTML-Parser, WebAssembly, CSS, XML, Bilder, Schriften, Videocontainer, Profildateien und die Nachrichten, die Seiten-, Worker- und Einstellungsprozesse an den Browser schicken.
> - **Shadow Stacks unter Linux und Windows:** Auf Prozessoren mit Shadow Stack (Intel CET, AMD ab Zen 3) laufen der Browser und alle Hilfsprozesse mit einer zweiten, für normalen Code unbeschreibbaren Kopie jeder Rücksprungadresse. Ein Speicherfehler, der eine Rücksprungadresse überschreibt, beendet dann den Prozess, statt ihn zu übernehmen. Dafür sind alle mitgelieferten Bibliotheken mit Kontrollfluss-Schutz gebaut und gekennzeichnet, und der WebAssembly-JIT führt den Shadow Stack bei Ausnahmen und Traps mit. Unter Windows sind alle Programme und mitgelieferten Bibliotheken mit `/CETCOMPAT` gebaut, sodass Windows den hardwaregestützten Stapelschutz für Browser und Hilfsprozesse einschaltet und auch in den Bibliotheken durchsetzt. Das Sicherheits-Gate lehnt jedes Release ab, in dem eine Datei die Kennzeichnung nicht trägt.
> - **Sicherheitstests vor jedem Release:** Ein Release erscheint erst, wenn die Tests von Sandbox, Phishing-Schutz, Banking-Fenster und Clear-Site-Data unter Linux und Windows bestanden sind, mit frischen Profilen, veralteten Listen und ohne Antwort der Online-Prüfung.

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

## Aus dem Quellcode bauen

Wer den Browser nur benutzen will, nimmt die fertigen Pakete unter [Installieren](#installieren). Für Entwickler:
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

Die veröffentlichten RPM-Pakete sind zusätzlich mit Link-Time- und profilgesteuerter Optimierung gebaut: erst ein
instrumentierter Build (`-DLADYBIRD_PGO=GENERATE -DLADYBIRD_ALLOW_SANDBOX_DISABLE=ON`), dann zeichnet
`Meta/pgo-train.py --build-dir <instrumentierter Build> --profile-dir <Profilordner>` mit Speedometer, JetStream und
MotionMark auf, wo die Zeit hingeht, und der eigentliche Build nutzt das Profil
(`-DLADYBIRD_PGO=USE -DLADYBIRD_PGO_DIR=<Profilordner> -DLADYBIRD_ENABLE_LTO=ON`). Das Profil umfasst auch den Rust-Code;
zum Zusammenführen braucht `pgo-train.py` ein `llvm-profdata` in der LLVM-Fassung von rustc (`rustup component add
llvm-tools` oder `--llvm-profdata`). Für den Alltag ist das nicht nötig.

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
Der Installer für Releases entsteht auf GitHub Actions ([`.github/workflows/windows-build.yml`](.github/workflows/windows-build.yml)):
erst die Bibliotheken aus vcpkg (im Cache), dann Browser und Installer; ist SignPath eingerichtet, werden die eigenen
Programme, der Deinstaller und der Installer dort signiert.

Das Banking-Fenster gibt es auch unter Windows (Menü → „Banking-Fenster öffnen“ oder der eigene Eintrag im Startmenü).
Der Installer zeigt auf der Seite „Datenschutz“, welche Verbindungen der Browser von sich aus aufbaut (Update-Prüfung,
Filter- und Schutzlisten), und lässt sie für neue Profile ausschalten; ändern lässt sich das jederzeit unter
Einstellungen → Datenschutz und Sicherheit → Automatische Verbindungen.
Der Installer ist noch nicht signiert, daher zeigt Windows beim Installieren „Unbekannter Herausgeber“; die Prüfsumme
`.sha256` und die Signatur `.asc` neben dem Installer belegen, dass er unverändert ist.

## Mitmachen

Fehlerberichte und Verbesserungen sind willkommen:

- **Fehler melden:** [Issues auf Codeberg](https://codeberg.org/msdong/Dumango_Browser/issues)
- **Sicherheitslücken:** bitte vertraulich, wie in der [Sicherheitsrichtlinie](SECURITY.md) beschrieben (koordinierte Veröffentlichung nach spätestens 90 Tagen, Kontakt auch in `.well-known/security.txt`)
- **Quellcode:** [git.dumango.com](https://git.dumango.com/msdong/Dumango_Browser), gespiegelt nach [Codeberg](https://codeberg.org/msdong/Dumango_Browser) und [GitHub](https://github.com/msdong/Dumango-Browser)
- **Code beitragen:** Pull Requests auf Codeberg

Fehler, die auch das Original betreffen, gehören zusätzlich zu [Ladybird](https://github.com/LadybirdBrowser/ladybird).

## Lizenz und Herkunft

Dumango Browser ist ein Fork von **Ladybird** und steht wie das Original unter der [BSD-2-Clause-Lizenz](LICENSE). Alle Urheberrechtshinweise der Ladybird- und SerenityOS-Entwickler bleiben erhalten. Ein großer Dank an das Ladybird-Team für die großartige Grundlage.

„Ladybird“ ist ein Name der Ladybird Browser Initiative. Dumango Browser ist ein unabhängiges Projekt und steht in keiner Verbindung zur Ladybird Browser Initiative.
