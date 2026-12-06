<p align="center">
  <a href="https://git.dumango.com/msdong/Dumango_Browser/src/branch/master/README.md"><img src="Documentation/badges/deutsch.svg" alt="Deutsch" height="32"></a>
</p>

<p align="center">
  <img src="Base/res/icons/dumango-logo.svg" alt="Dumango Browser Logo" width="160" height="160">
</p>

<h1 align="center">Dumango Browser</h1>

<p align="center">
  <strong>A modern, fully open source fork of the Ladybird browser.</strong><br>
  Independent web engine · German interface · More privacy · Open source under BSD-2-Clause
</p>

<p align="center">
  License: <a href="LICENSE">BSD-2-Clause</a> · Platform: Linux · Based on: Ladybird
</p>

---

> [!IMPORTANT]
> **Dumango Browser is a fork of [Ladybird](https://github.com/LadybirdBrowser/ladybird).** It is based on the source code of the Ladybird project, but is developed independently and is not an official product of the Ladybird Browser Initiative. Dumango Browser is fully open source under the BSD-2-Clause license.

## What is Dumango Browser?

Dumango Browser is a **modern fork of [Ladybird](https://ladybird.org)**, the truly independent web browser with its own engine built around web standards. Dumango Browser takes over Ladybird's engine and multi-process architecture and adds features for everyday use: reader view, HTTPS-only mode, a better content blocker, a modern bookmarks menu and a fully German interface.

Dumango Browser is **fully open source**. All source code, all resources and the build system are in this repository; there are no proprietary parts and no telemetry.

> [!NOTE]
> Dumango Browser is in **beta**. Like Ladybird, it is still in development; expect bugs and missing features.

## Improvements over Ladybird

### New features

The features are grouped by area, each area with its own subtle color.

> [!IMPORTANT]
> **Security and privacy**
>
> - **Banking window**: Menu → "Banking-Fenster öffnen" starts a separate, isolated profile for online banking, recognizable by the green window frame and the green "Banking" badge in the address bar: HTTPS only, no cookies of embedded third parties, no extensions, no certificate exceptions, no permissions, no external apps, only documents such as bank statements as downloads, no history and no cache, cookies and session data in memory only and deleted on close, no WebSockets into the local network, no remote control, credentials only with a master password, and every website in its own isolated process. The same on Windows, where it can also be started from the Start menu entry "Dumango Browser Banking-Fenster", has a taskbar group of its own, and runs its pages only in a process with the complete sandbox (low integrity, restricted token, job), or not at all. You confirm your banks by their exact address ("Als Bank speichern"); any other page is clearly marked there, and links to other websites open in a normal window.
> - **Phishing protection on redirects**: If a page redirects to a listed phishing page, the warning appears before its content loads.
> - **Hint to use the banking window**: Opening the page of a well-known bank, savings bank, broker or payment service, or one of the banks saved in the banking window, in a normal tab shows a bar offering to open it in the banking window. The list ships with the browser, detection runs only on the device, and look-alike addresses do not count. Can be turned off under Settings → Privacy and Security.
> - **HTTPS only**: On by default. Websites always load encrypted. Without HTTPS, Dumango Browser asks before loading a page unencrypted. A mismatching certificate can only be trusted for devices on the local network and development servers, never for public websites.
> - **Browser pages and data: pages protected**: Websites cannot open the settings or other pages of the browser, nor show whole pages from `data:` addresses in a tab (a short notice at the bottom of the window then says why nothing happens); the reader view is cleaned in the main process and runs no smuggled-in scripts. The profile is readable by its own user only.
> - **Address bar without credentials**: A user name and password inside an address (`https://bank.example@other-site.example`) are not shown in the address bar, so it always shows the real server.
> - **Safe download names**: Invisible and direction control characters (which make `invoice<RLO>fdp.exe` look like `invoiceexe.pdf`), characters Windows forbids, device names such as `CON` and trailing dots and spaces are removed or replaced in file names. On Windows, downloads carry the Mark of the Web so SmartScreen and Office's Protected View check them; on macOS the quarantine flag.
> - **Protection from phishing and malware**: Known phishing and malware addresses (Phishing.Database, OpenPhish, URLhaus) are blocked before loading, with a clear warning page. The check runs locally; optionally Google Safe Browsing checks as well with your own API key, sending only 4-byte hash prefixes; the key is kept encrypted in the system keystore, and the settings show it only as "Schlüssel gespeichert" with a green check mark, never in plain text, with buttons to change or remove it; a link in the settings leads straight to the page where you create the free key. "Als Phishing melden" in the site menu blocks a page immediately and can report it to Phishing.Database, Netcraft or Google.
> - **Password manager**: After signing in, the browser asks at the address bar whether to save the password, also on pages that sign in by script; the username can be corrected. On the next visit it fills in the saved sign-in for exactly that website, but only on HTTPS pages and only into a visible password field; on unencrypted pages and with hidden fields you pick the sign-in yourself by clicking into the field. Passwords are stored encrypted in the profile, their key in the system keyring. An optional master password (Argon2id) protects passwords and passkeys additionally, even without a keyring; they lock again after 15 minutes of not being used and when the screen locks. Fields for a new password offer a strong random password. When the key lies in a file only, the settings warn about it, and after the first saved password the browser offers a master password once; while setting one, a meter shows how strong it is. Under Settings → Passwords and passkeys all sign-ins can be searched, viewed, copied and deleted; passwords, passkeys, addresses, protection and backup each have a segment of their own there. The export writes the browser's own encrypted file, a password-protected Bitwarden file (also for Vaultwarden, encrypted) or CSV for other browsers (unencrypted, only after a clear warning); password-protected Bitwarden files can be imported as well. As in Chrome and Brave, the list of saved sign-ins and addresses appears only when you click into the field yourself, move into it with the keyboard or press the down arrow in it, never by itself as a page loads, in background tabs or after a restart; it hangs from the field of the visible tab, names the website and closes on a tab or window switch, on scrolling and with Escape. The list below the field leaves the keyboard alone: typing goes on into the field, the arrow keys and Enter choose, Escape closes it.
> - **Check passwords for data breaches**: If you turn it on (Passwords and passkeys → Protection), the browser checks whether saved passwords appeared in known data breaches and marks them. Only the first 5 characters of a SHA-1 hash go to Have I Been Pwned (k-anonymity, with padded answers), never a password; the comparison happens on the device and the result stays in memory only.
> - **Security keys (YubiKey)**: Signing in with a USB security key such as a YubiKey works, for example at Google: the browser asks the key via libfido2 (CTAP2 and U2F), a window tells you to plug it in and touch it and lets you cancel; if the key has a PIN, the browser always asks for it, on every website, so that nobody gets into your accounts with the key alone, also on sites that require user verification (following CTAP 2.1: PIN keys get the PIN, keys with a fingerprint check by themselves; the browser checks the key's answer before the site gets it). Without a key plugged in, the browser waits up to a minute for one. Older U2F registrations are found as well. New security keys can be registered with websites via "Sicherheitsschlüssel verwenden" in the passkey dialog. On Windows the browser asks the key through the system's WebAuthn, with the Windows dialog for touch and PIN (not yet tested).
> - **Passkeys**: Websites can create passkeys with `navigator.credentials` and sign in with them without a password. The browser asks first and shows the origin it verified itself. If a website asks for confirmation of identity, the system asks for the account password or fingerprint (polkit). Passkeys are stored encrypted in the profile, their key in the system keyring (Secret Service on Linux, DPAPI on Windows). Under Settings → Privacy all passkeys can be viewed and deleted. The JSON API of WebAuthn (`parseCreationOptionsFromJSON`, `parseRequestOptionsFromJSON`, `toJSON`), which the Discord login uses for passkeys, for example, is there as well.
> - **Better content blocker**: Besides EasyList, the lists of uBlock Origin are available and on together with EasyList. Scriptlets (`##+js(...)`) run before the page's own scripts and defuse sites that show blocked ads again or detect ad blockers; AdShield, which shows blocked ads again from domains that change all the time, is recognized by the shape of its addresses on welt.de, bild.de and the publisher's other sites; the trusted scriptlets of uBlock Origin (`trusted-...`) may, as there, only be used by its own lists. `$redirect` rules load harmless stand-ins in place of blocked ad and tracking scripts, images, sounds and videos, so that pages waiting for them keep working; procedural filters such as `:has-text()` and `:remove()` hide what CSS alone cannot match. "Element blockieren…" in the context menu hides an element or an area around it for good, ads in frames included, and removes an ad background picture; a layer over the page such as a cookie notice is recognized as a whole, and the page can scroll again afterwards. Right after, a bar takes it back; later, hidden elements show again one by one or all together: in the site menu ("Von dir ausgeblendet"), in the context menu and under Settings → Content blocking → Hidden elements, sorted by website. Blocked ad embeds no longer leave empty areas, and a counter in the address bar shows blocked requests. The site menu lists per tab what was blocked (host, type, count); single hosts can be allowed and blocked again there for that website. Exceptions for whole websites can be entered by hand. Rule changes only restyle the documents where something really changes.
> - **Per-site settings**: JavaScript, cookies, and pop-ups and redirects can be allowed or blocked for each website (an icon in the address bar shows blocked pop-ups and can allow them for the site; the pop-up blocker can also be turned off entirely under Privacy), in addition to location, microphone, camera, notifications, autoplay and dark mode. Notifications can be allowed or blocked for every encrypted website in the site settings (the icon at the left of the address bar), also before the page asks for them. "Alle Einstellungen" in the site menu shows every permission and content setting of the site right in the card, without opening the settings window.
> - **Camera and screen sharing**: With permission, websites can use the camera (`getUserMedia`) and show its picture in a video element; the browser asks per site, remembers the answer (in private windows and on banking sites it asks every time), and the permission can be taken back in the site menu and in the settings, which turns the camera off at once. While filming, the tab and the address bar show a camera symbol. A site sees the camera only by an id of its own, never by the system's device name. Screen sharing (`getDisplayMedia`) only follows a click in the page and asks every time: on Wayland you pick the screen or window in the desktop's dialog (portal, PipeWire), on X11 and Windows in the browser's dialog. Cameras come through Qt Multimedia (V4L2 on Linux, Media Foundation on Windows); the page itself never gets access to the device. In calls (WebRTC, such as Jitsi) the camera goes out as VP8, and the others' video comes in as VP8 or VP9 (libvpx). A USB camera plugged in during a call shows up in the page's camera choice at once (`devicechange`), and when it is unplugged its video track ends cleanly. Settings → Website-Berechtigungen offers a preferred camera that websites get first. When a camera asked for explicitly is missing, the browser reports an `OverconstrainedError` as the standard asks, and `getCapabilities()` describes camera and microphone tracks.
> - **Manage site data**: Settings → Privacy → "Website-Daten verwalten" shows for every website how many cookies and how much storage it uses, with search. Cookies, local storage and Cache Storage can be deleted per website or for all shown, also directly from the site menu (including subdomains). Cookies are found through an index by domain instead of going through all of them. Session cookies end with the browser, unless it restores the last session.
> - **Clear data on exit**: Settings → Privacy → "Beim Beenden löschen" can delete cookies and site data, the cache, the history and the download list when the browser closes. Single sites can be set to always delete or to keep, also in the site settings, for example to stay signed in to your mail provider. After a crash, the data is deleted at the next start. Open and pinned tabs, bookmarks and passwords stay.
> - **Connection security**: The site menu shows how secure the connection is and shows the certificate details compactly right in the menu, with colored status, remaining validity and SHA-256 fingerprint. Unencrypted devices on the home network can be marked as trusted permanently, which removes the "Nicht sicher" warning.
> - **Certificates on the home network**: Valid certificates issued for another name (such as a NAS reached by its local IP) can be trusted specifically, until quitting or permanently.
> - **Fingerprinting protection**: Like in Brave, canvas and WebGL readouts get imperceptible noise per website and session, the graphics card and processor count are only named roughly; Global Privacy Control is on by default.
> - **Certificate Transparency**: Like in Chrome, the certificate of a public website must appear in at least two known CT logs, otherwise it is refused; secretly issued certificates stand out this way. Local addresses and explicitly trusted certificates are exempt. The log list updates itself daily, checked against Google's signature; the settings show its state.
> - **Unlock duration**: The unlock dialog asks how long the passwords stay unlocked (1 minute up to closing the browser); a lock in the toolbar shows the time left and locks with a click. Screen lock and sleep lock immediately, the banking window asks every time; the keys stay out of swap. On Linux the passwords can optionally be unlocked with a fingerprint or the system sign-in (polkit); if something it needs is missing, such as a running keyring, the reason is shown right below the switch. Windows Hello will follow.
> - **Private window**: pages only over HTTPS (as with HTTPS-Only), Cookies, storage, IndexedDB, Cache Storage, HSTS additions and permissions only in memory, no disk cache, no service workers, no history, no password saving, no session restore; everything disappears with the last private window.
> - **Sync, end-to-end encrypted**: Settings → Synchronisierung keeps bookmarks, passwords, settings and the reading list in sync between your devices, without an account and without a Dumango server: through a folder (Syncthing, Nextcloud or ownCloud client, network share, USB stick) or a WebDAV server (Nextcloud, ownCloud, NAS, HTTPS only). Everything is encrypted on the device first (Argon2id and AES-256-GCM), the folder or server only sees encrypted files; the sync password is stored nowhere. Each device writes only its own file, every item is merged on its own and the newest change wins. Before any change the browser keeps a backup copy in the profile; turning the sync off deletes nothing. Works on Linux and Windows.

> [!TIP]
> **Interface and usability**
>
> - **New tab**: Gradient, large clock, content blocker statistics, and your own favorite tiles with the search box of the chosen search engine, placed at the top of the page as in Brave; the favorites stay in one row that scrolls sideways with arrows on the left and right, the mouse wheel or the touchpad. The gear icon shows and hides the areas.
> - **Permission prompts**: When a website asks for notifications, location, microphone or camera, a plain card in the style of the other dialogs appears below the icon at the left of the address bar: a colored symbol per permission, a short question, who wants what, and the answers below, "Erlauben" in the accent color of the chosen theme (light and dark). Microphone, camera and location offer "Immer erlauben", "Nur dieses Mal" and "Nie erlauben", notifications "Erlauben" and "Nie erlauben". The prompt to save a password looks the same. When a site is allowed but the system's location service is off, the card says so and can open the system's location settings ("Privacy & Security > Location" on GNOME, "Privacy > Location" on Windows).
> - **Autoplay**: By default websites play neither video nor audio by themselves, only after a click in the page. Under Settings → Berechtigungen the default can be set to "Audio blockieren" (muted videos play), "Bei Ton fragen" (the browser asks once per website; "Erlauben" reloads the page and plays) or "Audio und Video erlauben"; exceptions for single websites are there and in the site menu.
> - **Link target as a card**: When the mouse is over a link, a small rounded card at the bottom edge of the page shows where it leads, with the domain highlighted.
> - **Profiles**: Settings → Profiles creates profiles with a name and color, opens, edits and deletes them. Deleted profiles go to the trash and can be restored.
> - **Consistent font**: Menus, drop-down lists, dialogs, pop-ups and the browser's own pages all use the same size.
> - **German interface**: Menus, dialogs, settings and all internal pages in German.
> - **Pages as in Chrome and Firefox**: When a page asks for Arial, Helvetica, Times New Roman or Courier New, the browser takes the system's fonts of the same widths (such as Liberation Sans or Nimbus Sans), and unknown fonts fall back to the serif font. With `hyphens: auto` the browser hyphenates German and English words at their syllables, with built-in patterns under free licenses, and `accent-color` colors sliders and progress bars too. Date fields, numbers and dates on a page follow the chosen language (3.12.2026, 12:30), and form buttons and validation messages are in German ("Datei auswählen", "Senden", "Bitte füllen Sie dieses Feld aus.").
> - **Error and crash pages**: When a website cannot be reached, the browser shows a card with a softly colored symbol for each kind of error (address not found, server not answering, timeout, no secure connection, page not found, no access, server error, blocked), a clear heading and short tips on what to do. HTTP errors such as 404 or 500 are explained in plain words. When a tab crashes or runs out of memory, a card in the same style offers "Neu laden" and the crash report. Light and dark.
> - **Modern dialogs**: Creating and using passkeys, the master password and the security key PIN appear in modern dialogs with a subtly colored symbol (violet key, amber lock, turquoise security key).
> - **Website messages**: Messages, questions and inputs from websites (`alert`, `confirm`, `prompt`) appear in the style of the other dialogs, below the address bar over the dimmed page: the site's icon in a softly tinted circle, the site in bold ("caldav.example.com meldet") and below it a note that the message comes from the website and not from the browser. Addresses that are too long are shortened at the front, so the part that names the site always stays visible; addresses with special characters show in Punycode. Plain "Abbrechen" and "OK" buttons (in the accent color) without system icons; Return confirms, Escape cancels, arrow keys and Tab move between the buttons. On Linux and Windows.
> - **Update dialog**: "Nach Updates suchen" answers in a modern dialog with its own title bar, which shows the logo right before the name Dumango Browser in its middle, and with a subtly colored symbol: a green check mark when everything is up to date, a blue arrow with old and new version when an update is available, and a red notice with "Erneut versuchen" when the check failed.
> - **Downloads**: The about:downloads page lists downloads by today, yesterday and older, with a search and one card per file showing a subtly colored file type, size, source, time and a progress bar with percent, speed and time left. Open, show in folder, pause, resume, cancel and download again sit as icons on the card, copying the address and removing in the ⋮ menu; "Liste leeren" clears the finished entries, and the files stay. The downloads button in the toolbar carries a ring that fills with the progress; its list shows percent, "13,2 von 60 MB · noch 31 Sek." and the speed for each file, with a gently gliding bar that jumps instead when reduced motion is set. The display redraws at most four times a second and is labelled for screen readers. On Linux and Windows.
> - **Download settings**: A section "Downloads" of its own in the settings, as in Brave: the download location with its full path, "Ändern…" opens the browser's folder dialog, "Zurücksetzen" returns to the system's downloads folder, and "Vor dem Download fragen, wo gespeichert werden soll" lets every download start at once and land where you save it. Only the browser's dialog sets the folder, never a website; folders with settings or self-starting programs (such as autostart) are refused, and if the chosen folder is unreachable (USB drive unplugged) downloads land in the default folder. On Linux and Windows.
> - **New tab with logos and weather**: The favorites show the current logo of their website, loaded fresh from the website. At the bottom right, a weather card shows the current weather of the chosen city in °C with a colored symbol, high and low, feels-like temperature, wind and a refresh button; the data comes free of charge and without an account from Open-Meteo, only after a city was chosen. Like in Brave, the search engine can be chosen right in the search box by clicking its logo; the choice, the city and the hidden areas are remembered.
> - **Ordered settings**: The categories follow a fixed order from General through Privacy, Passwords and Banking to Advanced and About; the settings open at General. Every category has a colored symbol, and its settings sit in rounded boxes. Every setting has a short description; background details wait behind "Mehr erfahren" and open by themselves when the search finds something there. All dropdowns and fields have the same width and line up on the right; in narrow windows they move below the text.
> - **Time zone**: Under Settings → General → Region you can choose the time zone in which websites and the browser's pages show times. The default is Europe/Berlin, or the system time zone on request.
> - **Tab groups**: Combine tabs into named, colored groups, collapse and expand them by clicking the group name, horizontally and vertically. Groups are saved with the session and restored after a restart.
> - **Recently closed**: The ten most recently closed tabs and windows right in the History menu.
> - **Fast canvases that are read back**: When a page reads a canvas again and again (image filters, games, drawing apps), the canvas draws in memory instead of on the GPU from the third readback on, as in Chrome and Firefox, so a readback no longer waits for the GPU; it is still shown through the GPU. Works on Linux and Windows.
> - **Fast start with pinned tabs**: On start, only the tab in front loads right away. Pinned tabs first show their icon and title from the history and load in the background once the tab in front has loaded, two to four at a time as in Chrome, started one after another; a tab that is clicked loads at once. The browser loads in the background only while memory allows: once it runs short, the other tabs wait with icon and title until you click them, so that the desktop and the mouse pointer do not stutter. With the memory saver at "Maximal", pinned tabs load only when clicked, as in Firefox, except those of the sites under "Immer aktiv lassen". The window stays responsive meanwhile, even when the computer is busy: restoring, favicons and spelling dictionaries are handled in the background, and a tab builds its dialog only once a page needs one. With 36 pinned tabs, the visible tab is loaded after 2.8 instead of 5.0 seconds, and the window shows almost at once. Works on Linux and Windows.
> - **Pinned tabs stay, restore after a crash**: Pinned tabs always come back at the next start, also when their window was closed while another one stayed open; they are only gone once you close or unpin them one by one. If Dumango ended unexpectedly (crash, kill, power loss), the pinned tabs are back at once, and a softly colored bar above the page says "Dumango wurde unerwartet beendet." with the number of tabs and the button "Tabs wiederherstellen" for all other tabs and windows, as in Brave. Works on Linux and Windows.
> - **Import data**: On first start and in the settings, the browser imports bookmarks and history from Firefox, Chrome, Brave and Opera, also from Flatpak and Snap installations, and passwords from their CSV export file. For Firefox, Chrome, Brave and Opera the passwords also come over directly, without an export file: for Chrome, Brave and Opera the browser gets the key from the system keyring (via DPAPI on Windows), for Firefox from its key4.db; the passwords are stored encrypted right away. A Firefox with a primary password is detected; its passwords then come via the export file. The most recently used profile is imported.
> - **Service workers**: Registered service workers run with `install`, `activate` and `waitUntil`, control the pages in their scope and answer their requests through `fetch` events. Cache Storage persists in the profile, for pages and service workers alike, with the body, status and headers of the responses; it can be deleted with the site data, and private windows and the banking window keep it in memory only. Registrations persist in the profile too: after a restart the worker controls the pages of its scope again and answers their requests. Page loads go through the worker as well, so a web app loads its pages offline from its cache, on reload and for links within the website; the browser takes a page's content only from a process that has shown nothing but that website, and only if the profile has a registration of that website for the address. As in other browsers they are on for all websites, but not in private windows, in the banking window, in third-party embedded frames or for websites with blocked cookies; they can be turned off under Settings → Advanced. Checked with twelve large websites, including YouTube, WhatsApp Web, Element, Excalidraw and Squoosh. Pages and workers exchange messages via `postMessage` and the Clients API. `update()` fetches the script again and installs a new worker only if its content has changed; `unregister()` removes the registration together with its workers. Changed caches are saved in batches, only their new responses; single responses over 16 MB stay in memory, so the browser stays smooth. Responses the server marked `no-store` (for pages also `no-cache` or a reload) are never shown out of date from a worker's cache; the browser fetches them from the network, taking the response the worker fetches for its cache at that moment instead of requesting the page a second time, and uses the worker's answer only without a network, so offline apps keep working. A worker may finish its work for 10 seconds after its page reloads, so its cache updates are kept, and a website's new worker scripts arrive by themselves as its pages load (soft update). Each website may keep up to 1 GB in its caches. Deleting a website's data stops its worker at once, without a restart. Navigation preload (`registration.navigationPreload` with `enable()`, `disable()`, `setHeaderValue()`, `getState()`): while the worker starts, the browser already loads the page from the network with the `Service-Worker-Navigation-Preload` header and hands it to the worker as `event.preloadResponse`; if the worker does not answer the page itself, the browser takes that response instead of requesting the page a second time. The setting stays with the registration in the profile, invalid header values are rejected. Redirects that a worker or a navigation preload delivers (such as to a sign-in page) are followed just like redirects from the network, also when the worker passes the page on with `fetch(event.request)`. Iframes and frames of a website are controlled by its worker too, as in other browsers, and can register workers themselves; requests of embed and object elements never reach it. Requests with a body (such as POST forms, `fetch()` and XHR with a body) go through the worker's `fetch` event as well. `clients.claim()` takes over the open pages of its scope at once, and `clients.matchAll()` and `clients.get()` find all windows and frames of the website, not only the page that started the worker. A worker script that does not load, has a syntax error or throws as it starts is rejected by `register()` and `update()` with a TypeError and never installed; the script is loaded only once for this. The worker's script and the scripts it loads with `importScripts()` stay with the registration in the profile, so a web app starts offline after a restart too; `update()` also compares the imported scripts. The running worker is taken over on navigations within its scope instead of being started anew. A new worker waits, as the standard says, while pages use the old one, unless it calls `skipWaiting()`. `self.registration.update()` and `unregister()` work inside the worker too, and `client.postMessage()` reaches every window and frame, with the worker as `source`. Opaque responses stay in the cache after a restart and count for `navigator.storage.estimate()` with a random padding, so a page cannot learn their size. The 1 GB limit also holds for responses without a length, and the browser stores at most 2 GB of a website's data. On pages with `Cross-Origin-Embedder-Policy` a worker's response is checked for `Cross-Origin-Resource-Policy` like one from the network. A worker that does not answer a request for 120 seconds or hangs in an endless loop is ended, and the request goes to the network. Registrations that one tab changes apply at once in the other tabs of the website too. A frame or page that is closed while the browser checks its worker for an update ends the check with it, so it holds up no further registrations of the website. Checked with the service worker tests of the web platform tests and 20 large websites. Regression tests in `Tests/ServiceWorker` run before every release.
> - **IndexedDB**: A website's databases stay in the profile, with their version, object stores, indexes, records and the counter for generated keys. After every committed write transaction the browser stores the changed databases together shortly after; deleted databases disappear from the profile too. Private windows and the banking window keep them in memory only, and they can be deleted with the site data. Databases over 64 MB and those of workers stay in memory.
> - **Origin Private File System (OPFS)**: Websites get their own private file system through `navigator.storage.getDirectory()`, as in Chrome, Firefox and Safari. Folders and files can be created, listed, read, moved and removed; `createWritable()` writes to a working copy that replaces the file only when it is closed (also through `pipeTo()`), and in workers `createSyncAccessHandle()` reads and writes directly, for example for SQLite databases in the browser. AI chats such as venice.ai keep images and history locally this way. The browser process keeps the files, not the web page itself: separate per website and embedding, with locks against concurrent writes and a limit of 10 GB per website. They show up under "Manage website data", go with the website data, and private windows and the banking window keep them in memory only. Works on Linux and Windows.
> - **Storage partitioning**: Embedded third-party sites, such as trackers in frames, get their own local storage, session storage, IndexedDB and Cache Storage for each site that embeds them, so they cannot recognize users across sites. "Website-Daten löschen" also removes what third-party frames stored on the site.
> - **Protection from tracking through addresses**: Links lose tracking parameters such as utm_*, fbclid or gclid, click redirects of Google, Facebook, YouTube and others are skipped, other sites see only the origin as the referrer, and BroadcastChannel is partitioned per site. The fingerprinting protection also adds noise to audio readbacks and shows pages only common fonts.
> - **Bars like in Brave**: A home button next to reload, the bookmarks bar with favicons and folders visible by default, compact tabs with "+" right next to them. The start page of the home button can be set under General → Start (new tab or an address of your own), and the button can be hidden. When the protection and filter lists update, a progress bar and a status line per list show what happens. The settings are sorted into the groups Basics, Protection and System. The search engines show their colored logos, shipped with the browser instead of loaded at runtime.
> - **Menu button with the Dumango mark**: At the top left, the menu button shows a "D" in violet with an orange mango leaf, clear even at small sizes and in lighter shades in the dark theme.
> - **Favicons in the settings**: The lists of websites (content blocker, passwords, passkeys, website data) show each site's favicon, from the local history, without asking the site.
> - **Call from the new tab**: The card "Anruf starten" opens a video and voice call with chat in Jitsi Meet, without an account, in a room with a random name or one of your own; an invitation link joins that room. Afterwards the link can be copied or sent by e-mail. An optional room password: once you sign in as the host with Google or GitHub in the call, the browser sets the password and turns the lobby on; the invitation never contains the password, which can be copied separately. The camera starts off and can be turned on in the call; the card can be hidden in the new tab.
> - **Push subscriptions**: Websites can subscribe to push messages through `registration.pushManager` (`subscribe()`, `getSubscription()`, `unsubscribe()`, `toJSON()`), with the notification permission and a valid server key. The browser keeps a connection to Mozilla's push service for this, only while there are subscriptions and automatic connections are allowed under Privacy; subscriptions and their keys are stored encrypted in the profile. Messages reach the service worker as a `push` event, which shows notifications from them; a click on one reaches it as `notificationclick` and may open a window, such as the right chat. Without an open page of the website, the browser starts a hidden, empty document of the website for this, which loads nothing from it and only runs the service worker, and closes it 30 seconds after the last message. Settings → General → Push messages turns push messages off entirely and removes subscriptions; a website that loses the notification permission loses its subscription too, and each website gets at most 120 messages an hour.
> - **Websites as apps**: Pages with a web app manifest can be installed as an app through an icon in the address bar. The app opens in a window of its own without tabs or address bar, appears in the Linux application menu, and links leading out open in the browser. Manage and uninstall under Settings → General → Installed apps; the Start menu entry on Windows follows.
> - **Extensions**: Settings → Allgemein → Erweiterungen installs Firefox (.xpi) and Chrome (.zip, .crx) extensions from a file. When a file would replace an installed extension of the same name, the browser says so first, lists any new permissions and replaces it only after "Ersetzen". Content scripts, the background page, the popup and the toolbar button (with badge) run; the extension's pages get `runtime` with messages and ports, `storage`, `i18n`, `tabs`, `windows`, `scripting`, `action`, `alarms`, `permissions` and `webNavigation`. Every extension has an origin of its own (`dumango-extension://`) and its own process for its background page; websites load only the files the extension shares. Private windows and the banking window run no extensions. An extension reaches only frames of websites it has permission for, not embedded pages of other websites; `activeTab` applies only once you invoke the extension in the tab, and only until the website changes. Not yet: context menus, keyboard shortcuts, webRequest and notifications of extensions (the calls do no harm).

> [!NOTE]
> **Reading and bookmarks**
>
> - **Reader view**: Articles in calm typography with whole sentences and clean paragraphs, offered only for recognisable articles, with light, sepia and dark mode, seven font sizes and reading time. Open it via the icon in the address bar or <kbd>Ctrl</kbd>+<kbd>Alt</kbd>+<kbd>R</kbd>. The page's scripts and styles are never taken over.
> - **Reading list**: "Zur Leseliste" in reader view saves the article text in the profile, so it can be read later even without an internet connection. `about:readinglist` (History menu → Leseliste anzeigen) lists all articles with search, an unread/read filter and removal.
> - **Modern bookmarks menu**: A searchable tree view with favicons and expandable folders instead of nested submenus.
> - **Arrange bookmarks with the mouse**: Entries and folders from the searchable list of a folder or of the » button can be dragged onto the bookmarks bar, put anywhere on it or dropped into a folder on the bar. An insertion mark shows where the entry lands, a folder lights up when it takes it, and Escape cancels. Entries on the bar itself can be rearranged the same way.
> - **Duplicate bookmarks**: Finds bookmarks that lead to the same page, shows before merging which stay and which are removed, and takes over missing titles. Folders can be moved by drag and drop in the bookmarks manager.
> - **Memory saver**: Settings → Tabs und Speicher unloads tabs you have not looked at for a while, in four levels as in Chrome and Brave: off, moderate (after 4 hours), balanced (after 1 hour and as soon as memory runs short, the default) and maximum (after 15 minutes and when memory runs short). When memory is about to run out, the browser unloads tabs at every level before the system ends programs. Tabs that play sound, use the microphone or location, download something, hold unsaved input or are pinned stay loaded. The list "Immer aktiv lassen" (keep sites active) keeps the tabs of chosen websites (and their subdomains) loaded, for example web apps, as in Brave. When memory runs short, the tab that frees the most memory and was not looked at for the longest goes first; when a single renderer nears its limit, the browser unloads one of its background tabs instead of losing all of its tabs. An unloaded tab loads again when clicked, its preview shows how much memory was freed, and after reloading a bar says that the tab had been unloaded. Tabs that stay in the background (such as pinned ones) release caches and memory they no longer need after 10 seconds and then every 15 minutes, without reloading; the memory shown no longer counts memory that was already freed, and the tab preview shows how much such a tab gave back in the background. Works on Linux and Windows.
> - **Back without waiting**: A back/forward cache keeps the three most recently left pages of a website frozen in memory for up to ten minutes. Going back or forward shows them instantly and exactly as they were left. Pages with frames, unload handlers, open connections or "no-store", as well as private windows, are left out. When memory runs short, the browser lets go of these pages in all tabs; they then load again when going back.
> - **Disk cache with automatic size**: Like Firefox and Chrome, the browser picks the size of the HTTP cache itself: 2 % of the free disk space, at least 80 MiB (but never more than a tenth of the free space) and at most 1 GiB, instead of a fixed 5 GiB before. Settings → Advanced takes a fixed value in MiB (0 = automatic) and shows the size that currently applies. When the limit goes down, the browser removes the least recently used entries right away. Works on Linux and Windows.

> [!NOTE]
> **Project and updates**
>
> - **Report bugs on Codeberg**: The feedback menu opens a prefilled issue in this repository.
> - **Own update check**: New versions are found through the release list of this repository. The list is signed, expires and cannot be rolled back to an older state; packages come with a checksum and signature, RPM packages additionally with a built-in GPG signature that rpm and dnf check themselves.
> - **Cookies encrypted**: the values of the cookies that keep you signed in to websites are sealed with AES-256-GCM in the profile; the key is in the system keystore.
> - **Banking sites recognized** (145 banks, payment services, crypto exchanges and ELSTER, plus patterns for regional savings and cooperative banks): typing the address of a bank or PayPal in a normal window asks in a dialog whether to open it in the banking window ("Im Banking-Fenster öffnen", "Hier fortfahren", "Nicht mehr fragen für diese Seite"); the address field of such sites is a quiet red. A site that only sounds like a bank (such as `sparkasse-anything.de`) does not count as one: its address field stays plain, and the dialog warns that it may be a fake. Recognized only from the shipped list and your own banks, without any network lookup; search engine pages never count as a bank, even when you search for one.
> - **Favorites like Brave**: up to 12 tiles in two rows of six, reorder by dragging along the row (the tile snaps into place and goes back when let go away from the row or on Escape) or with the keyboard (Space picks up, arrow keys move, Space puts down), edit with the pencil, names without "www."; a switch between "Favoriten" and "Häufig besucht" (from the local history).
> - **Browser update in the settings**: a section of its own with the installed version, "Jetzt nach Updates suchen", when the browser last looked, and how often it looks by itself (hourly, every 4 hours, daily, every 2 days, weekly or off). A new version opens the update dialog. The signed list comes from git.dumango.com; when an address does not answer, the check tries the other addresses there and on Codeberg one after another.
> - **One-click update** (Fedora/RPM, from 2026.48.131): "Nach Updates suchen" offers "Jetzt installieren", downloads the RPM from this repository's [releases](https://git.dumango.com/msdong/Dumango_Browser/releases), checks its size and SHA-256 against the signed list and installs it after one password prompt; "Neu starten" then restarts the browser with all windows and tabs. A package that does not match is deleted and nothing is installed. If the password prompt is cancelled, the current version stays unchanged, and "Erneut versuchen" installs the already checked package without a new download, as it does when another installation is running (such as the automatic updates of Ubuntu). On Ubuntu, Linux Mint and Debian the browser installs the .deb the same safe way through pkexec (the package recommends it); PackageKit is used only where pkexec is missing and PackageKit takes the package as a sealed file instead of a path. On Windows the browser downloads the signed installer, checks its size and SHA-256 and installs it after the User Account Control prompt; then it restarts with all windows and tabs, and if the installation fails, the installer goes back to the previous version.

> [!NOTE]
> **More new features**
>
> - **Spell checking on Linux**: locally with the system's dictionaries (Enchant), German and English mixed, with corrections in the context menu.
> - **Translating pages on Linux**: locally with Bergamot, the engine Firefox translates with; the browser downloads and checks the language models when needed, and the text of a page never leaves the computer.
> - **Address autofill**: saved addresses (encrypted like the passwords) fill order and contact forms when picked.
> - **DNS over HTTPS**: Cloudflare, Quad9, Mullvad or your own server, so the names of the sites you visit are resolved encrypted. A DNS server in the home network such as Pi-hole, AdGuard Home or Ferrous DNS can be entered too (UDP, TLS or HTTPS); the input field understands whole addresses such as `192.0.2.10:53` and explains wrong input. When a DNS filter blocks an address (answer 0.0.0.0), the error page says so and names the way out, instead of "the server does not answer".
> - **Password backup**: export and import as a file, encrypted with a password of its own (Argon2id and AES-256-GCM), also as a password-protected Bitwarden file and, after a warning, as unencrypted CSV.
> - **Screenshots**: The icon on the right of the address bar captures the visible part, the whole page including what lies further down, or an area dragged out on the page. It always asks where to save the file, and in a private or banking window it leaves no trace of where it went.
> - **Calculator and units in the address bar**: Typing a calculation such as `12*7+3`, `sqrt(2)` or `200 + 10%`, or a conversion such as `10 km in mi`, `70 °F in °C` or `1 GiB in MB`, shows the result right away at the top of the suggestions, with German number formatting; a click copies it. It is worked out on the device only, nothing goes to a search engine.
> - **PDF in a tab**: PDF files open right in the tab in the built-in pdf.js viewer, in German: page through, search, zoom, rotate, highlight text, add notes and signatures, and download. The viewer runs with an origin of its own, isolated from the website.
> - **QR code for the page**: Right-click the address bar or the page → "QR-Code für diese Seite…" shows a QR code of the address to open it on a phone; it can be copied as an image or saved. The code is made on the device.
> - **Cookie banners rejected automatically**: cookie banners are answered with "reject all", also where that means opening the banner's settings and switching off purposes one by one. The rules of Consent-O-Matic (Aarhus University, MIT License) for more than 200 platforms such as Cookiebot, OneTrust, Usercentrics or Didomi are built in; nothing is downloaded. It can be turned off in Settings → Content blocking ("Inhaltsblockierung"), and for single websites together with the ad blocker.
> - **Printing with preview**: Ctrl+P or Edit → "Drucken…" shows the page as it will be printed, with the page's print styles and page breaks that never cut a line. From there the system's print dialog sends it to a printer, or it is saved straight to a PDF file, with optional headers and footers (title, date, address, page number). `window.print()` and the print button of the PDF viewer open the preview too.
> - **Passkeys right in the username field** (conditional mediation): sites such as Google or GitHub offer their passkeys in the sign-in field's dropdown, beside saved passwords and a security key.
> - **Identifies as Chrome** (as Brave does): no more warnings about unknown browsers, a smaller fingerprint; Settings → Advanced → "Als Ladybird zu erkennen geben" turns the Ladybird name back on. Only towards Google and Cloudflare does the browser also name "Ladybird": their sign-in and bot checks (Google account, Cloudflare Turnstile) turn away a browser that claims to be Chrome only.
> - **Seite funktioniert nicht…** (help menu and context menu): saves a description, screenshot, address, the page's error messages and the browser configuration locally in a folder under Downloads, without sending anything.

### Security

> [!IMPORTANT]
> - **Sandbox escape fixed:** A document embedded through a sandbox without scripts could still run script via a `javascript:` link in a pop-up. Dumango Browser now respects the sandbox of the initiator.
> - **`--disable-sandbox` only in developer builds:** Release builds can no longer be started without the process sandbox. The environment variable `LADYBIRD_SANDBOX_DEBUG` does not change their sandbox either.
> - Additional sandbox tests from the Web Platform Test suite.
> - **Cookies stay in the network process:** The network process sets the Cookie header itself and stores what `Set-Cookie` says through the browser process before the response moves on. Page processes never see `Set-Cookie` fields and cannot send a Cookie header of their own, so HttpOnly cookies reach a renderer by no path, as in Chrome. `document.cookie` and sign-ins work as before. Only tests and WebDriver sessions still see the fields.
> - **Local files confined on Windows:** A local HTML file that is opened may read only its own folder on Windows too (never a whole drive, the user folder or the profile), checked on the file that was actually opened, so links and junctions do not lead outside.
> - **No renderer without a sandbox:** On systems without a renderer sandbox (such as FreeBSD) no page process starts, instead of running unprotected.
> - **Tamper-proof update installation:** The one-click update has a helper owned by root install only a copy of the package that no one but root can change, after checking it against the SHA-256 from the signed list, on Fedora as on Ubuntu, Linux Mint and Debian. Other software of the user can no longer swap the package, not even while the password is typed; no package manager gets a path in the user's directory any more. The helper checks the signature of the release list itself with the release key, that the list has not expired and that it names exactly this package, so that even another program calling it can install only a signed release, and never an older version.
> - **Site isolation in the network process (opaque response blocking):** The network process hands a page process a response from another site only if CORS lets it read the response or ORB allows it to be embedded as an image, video, script or style sheet, as Chrome and Firefox do following the Fetch standard. HTML, JSON, XML, PDF and other data of other sites, and responses with `Cross-Origin-Resource-Policy: same-site` or `same-origin`, arrive there only as an empty response, as in Chrome; their content no longer reaches a compromised renderer. For a navigation to another site, the process that starts it gets no more than the first 1445 bytes; only the process of the target page gets the rest.
> - **Renderer sandbox on Windows:** On Windows, page processes start with a restricted token (no privileges, administrator groups only to deny access) at low integrity, in a job object without processes of their own, the clipboard or other programs' windows, and with exploit mitigations (forced ASLR, no injected DLLs, no DLLs written by renderers). They can neither change nor read the user's files and registry, nor open the browser or other programs: a renderer reads only the browser's program and resource folders. No renderer starts without this confinement. The image decoder, which handles the images of every website, starts confined in the same way. Not yet tested on a real Windows.
> - Automated tests check with every build that a taken-over renderer on Linux can neither read files nor reach the network or other programs, and that random messages from renderers crash no other process; fuzzers for these messages come along.

All changes in detail are in the [CHANGELOG](CHANGELOG.md), the speed measurements in [Documentation/Performance.md](Documentation/Performance.md).

## Architecture

Dumango Browser uses Ladybird's [multi-process architecture](Documentation/ProcessArchitecture.md): a UI process, isolated WebContent processes per website, and separate processes for networking, image decoding, compositing and media. The core libraries come from Ladybird and SerenityOS:

- **LibWeb** – web rendering engine
- **LibJS** – JavaScript engine
- **LibWasm** – WebAssembly
- **LibCrypto / LibTLS** – cryptography and TLS
- **LibHTTP** – HTTP/1.1 client
- **LibGfx** – 2D graphics and image formats
- **LibUnicode** – Unicode and localization
- **LibMedia** – audio and video playback
- **LibCore** – event loop and operating system abstraction
- **LibIPC** – communication between the processes

## Build and install

Dumango Browser is built from source and then installed as a package. The first build takes an hour or more; the
steps themselves are short. You need an internet connection and about 25 GB of free disk space.

### Linux

**1. Install the prerequisites**

Fedora:

```bash
sudo dnf install autoconf-archive automake ccache cmake curl git glslang libdrm-devel liberation-sans-fonts \
    libglvnd-devel libtool nasm ncurses-devel ninja-build patchelf pcre2-devel perl-FindBin perl-IPC-Cmd perl-lib \
    libvpx-devel perl-Time-Piece pulseaudio-libs-devel qt6-qtbase-devel qt6-qtmultimedia-devel qt6-qtpositioning-devel qt6-qttools-devel \
    qt6-qtwayland-devel rpm-build tar unzip xcb-util-wm-devel zip zlib-ng-compat-static
```

Debian and Ubuntu:

```bash
sudo apt install autoconf autoconf-archive automake build-essential ccache cmake curl fonts-liberation2 git \
    glslang-tools libdrm-dev libgl1-mesa-dev libncurses-dev libvpx-dev libpcre2-dev libpulse-dev libtool libwayland-dev libxcb-icccm4-dev \
    nasm ninja-build pkg-config python3-venv qt6-base-dev qt6-multimedia-dev qt6-positioning-dev qt6-tools-dev-tools qt6-wayland tar \
    unzip zip
```

Dumango Browser needs Qt 6.10 or newer and CMake 3.30 or newer. Older distributions, such as Debian 13, ship older
versions; what to do then is in the [build instructions](Documentation/BuildInstructionsLadybird.md).

Every distribution also needs a Rust toolchain, most easily via [rustup](https://rustup.rs/). Open a new terminal
afterwards:

```bash
curl --proto '=https' --tlsv1.2 -sSf https://sh.rustup.rs | sh
```

**2. Get the source and build**

```bash
git clone https://git.dumango.com/msdong/Dumango_Browser.git
cd Dumango_Browser
./Meta/dumango.py build
```

To try it without installing, `./Meta/dumango.py run` starts the freshly built browser directly.

**3. Install as a package**

```bash
./Meta/dumango.py package --install
```

This builds the right package for your system, an RPM on Fedora or a Debian package on Debian and Ubuntu, and
installs it; you are asked for your password. The package is called `dumango-browser-<version>`, for example
`dumango-browser-2026.48.176-1.fc45.x86_64.rpm`, and replaces an older `ladybird` package by itself. Without
`--install` it ends up in `Build/packages` and can be installed like this:

```bash
# Fedora (the package you built yourself is not signed, hence --nosignature)
sudo rpm -Uvh --nosignature Build/packages/dumango-browser-*.rpm
# Debian and Ubuntu
sudo apt install ./Build/packages/dumango-browser-*.deb
```

Dumango Browser then lives in `/opt/dumango-browser` and shows up as **Dumango Browser** in the application menu; in a
terminal it starts with `dumango-browser`.

**Update**

From version 2026.48.131 on, the browser does it itself: menu → "Nach Updates suchen…" → "Jetzt installieren". Signed
RPM packages for Fedora are also on the [releases](https://git.dumango.com/msdong/Dumango_Browser/releases) page, each
with a `.sha256` checksum and an `.asc` signature. From source:

```bash
cd Dumango_Browser
git pull
./Meta/dumango.py package --install
```

Bookmarks, settings, passwords, passkeys, history and downloads are kept on every update: they live in the profile
folder, which every version looks for in the same place, and a test makes sure of it.

**Uninstall**

```bash
# Fedora
sudo rpm -e dumango-browser
# Debian and Ubuntu
sudo apt remove dumango-browser
```

This removes only the program. Your profile with all your data stays.

### Windows

From 2026.48.174 on there is an installer for Windows 10 and 11 (64-bit): download `dumango-browser-<version>-win64.exe`
from the [releases](https://git.dumango.com/msdong/Dumango_Browser/releases) and run it. It installs to
`C:\Program Files\Dumango Browser`, adds shortcuts to the start menu and the desktop and registers the browser with
Windows, so that it can be made the default browser under Einstellungen → Allgemein → "Standardbrowser". After that the
browser updates itself, always with the Windows installer, while Linux machines get their RPM or .deb. The profile with
bookmarks, passwords and history lives in `%LOCALAPPDATA%\Ladybird` and `%APPDATA%\Ladybird` and is kept on updates
and on uninstalling; passwords, passkeys and cookies are encrypted there with DPAPI.

Pages run in a sandbox: the page process has low integrity, a restricted token that cannot read the user's files, no
privileges, no child processes, and sits in a job without clipboard and other windows. The first start after an
installation and after the computer starts can take more than a minute, as Windows Defender checks each of the
program files, which are not signed yet; a small window "Dumango Browser wird gestartet …" shows this at once and
closes as soon as the browser is there.

Building it yourself: install the Visual Studio 2022 Build Tools, LLVM (clang-cl), CMake, Ninja, Python 3, Git, Rust and
NSIS, then run `cmake --preset Release -B Build\release -DCMAKE_C_COMPILER=clang-cl -DCMAKE_CXX_COMPILER=clang-cl` and
`ninja -C Build\release` in the x64 developer command prompt and, for the installer,
`python Meta\package-windows.py --build Build\release --version <version> --output dumango-browser-<version>-win64.exe`.

The installer's "Datenschutz" page lists the connections the browser makes by itself (update check, filter and
protection lists) and lets you switch them off for new profiles; Settings → Privacy and Security → Automatic connections
can change that at any time. The banking window is available on Windows too (menu → "Banking-Fenster öffnen" or its own Start menu entry). The
installer is not signed yet, so Windows shows "Unknown publisher" while installing; the checksum `.sha256` and the
signature `.asc` next to the installer show that it is unchanged.

## Contributing

Bug reports and improvements are welcome:

- **Report bugs:** [Issues on Codeberg](https://codeberg.org/msdong/Dumango_Browser/issues)
- **Source code:** [git.dumango.com](https://git.dumango.com/msdong/Dumango_Browser), mirrored to [Codeberg](https://codeberg.org/msdong/Dumango_Browser)
- **Contribute code:** Pull requests on Codeberg

Bugs that also affect the original belong to [Ladybird](https://github.com/LadybirdBrowser/ladybird) as well.

## License and origin

Dumango Browser is a fork of **Ladybird** and, like the original, is licensed under the [BSD-2-Clause license](LICENSE). All copyright notices of the Ladybird and SerenityOS developers are preserved. Many thanks to the Ladybird team for the great foundation.

"Ladybird" is a name of the Ladybird Browser Initiative. Dumango Browser is an independent project and is not affiliated with the Ladybird Browser Initiative.
