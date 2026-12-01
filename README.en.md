<p align="center">
  <a href="https://codeberg.org/msdong/Dumango_Browser/src/branch/master/README.md"><img src="Documentation/badges/deutsch.svg" alt="Deutsch" height="32"></a>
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
> - **Banking window**: Menu → "Banking-Fenster öffnen" starts a separate, isolated profile for online banking, recognizable by the green window frame and the green "Banking" badge in the address bar: HTTPS only, no cookies of embedded third parties, no extensions, no certificate exceptions, no permissions, no external apps, only documents such as bank statements as downloads, no history and no cache, cookies and session data in memory only and deleted on close, no WebSockets into the local network, no remote control, credentials only with a master password, and every website in its own isolated process. On Windows the banking window is only available once the renderers there have a sandbox. You confirm your banks by their exact address ("Als Bank speichern"); any other page is clearly marked there, and links to other websites open in a normal window.
> - **Phishing protection on redirects**: If a page redirects to a listed phishing page, the warning appears before its content loads.
> - **Hint to use the banking window**: Opening the page of a well-known bank, savings bank, broker or payment service, or one of the banks saved in the banking window, in a normal tab shows a bar offering to open it in the banking window. The list ships with the browser, detection runs only on the device, and look-alike addresses do not count. Can be turned off under Settings → Privacy and Security.
> - **HTTPS only**: On by default. Websites always load encrypted. Without HTTPS, Dumango Browser asks before loading a page unencrypted. A mismatching certificate can only be trusted for devices on the local network and development servers, never for public websites.
> - **Browser pages and data: pages protected**: Websites cannot open the settings or other pages of the browser, nor show whole pages from `data:` addresses in a tab (a short notice at the bottom of the window then says why nothing happens); the reader view is cleaned in the main process and runs no smuggled-in scripts. The profile is readable by its own user only.
> - **Protection from phishing and malware**: Known phishing and malware addresses (Phishing.Database, OpenPhish, URLhaus) are blocked before loading, with a clear warning page. The check runs locally; optionally Google Safe Browsing checks as well with your own API key, sending only 4-byte hash prefixes; a link in the settings leads straight to the page where you create the free key. "Als Phishing melden" in the site menu blocks a page immediately and can report it to Phishing.Database, Netcraft or Google.
> - **Password manager**: After signing in, the browser asks at the address bar whether to save the password, also on pages that sign in by script; the username can be corrected. On the next visit it fills in the saved sign-in for exactly that website. Passwords are stored encrypted in the profile, their key in the system keyring. An optional master password (Argon2id) protects passwords and passkeys additionally, even without a keyring; they lock again after 15 minutes of not being used and when the screen locks. Fields for a new password offer a strong random password. When the key lies in a file only, the settings warn about it, and after the first saved password the browser offers a master password once; while setting one, a meter shows how strong it is. Under Settings → Passwords and passkeys all sign-ins can be searched, viewed, copied and deleted; passwords, passkeys, addresses, protection and backup each have a segment of their own there. The export writes the browser's own encrypted file, a password-protected Bitwarden file (also for Vaultwarden, encrypted) or CSV for other browsers (unencrypted, only after a clear warning); password-protected Bitwarden files can be imported as well. On sign-in pages that select the account field as they load, a click into the field offers the saved sign-ins.
> - **Security keys (YubiKey)**: Signing in with a USB security key such as a YubiKey works, for example at Google: the browser asks the key via libfido2 (CTAP2 and U2F), you touch it to confirm, with a PIN if needed. Older U2F registrations are found as well. New security keys can be registered with websites via "Sicherheitsschlüssel verwenden" in the passkey dialog. On Windows the browser asks the key through the system's WebAuthn, with the Windows dialog for touch and PIN (not yet tested).
> - **Passkeys**: Websites can create passkeys with `navigator.credentials` and sign in with them without a password. The browser asks first and shows the origin it verified itself. If a website asks for confirmation of identity, the system asks for the account password or fingerprint (polkit). Passkeys are stored encrypted in the profile, their key in the system keyring (Secret Service on Linux, DPAPI on Windows). Under Settings → Privacy all passkeys can be viewed and deleted.
> - **Better content blocker**: Blocked ad embeds no longer leave empty areas, and a counter in the address bar shows blocked requests. The site menu lists per tab what was blocked (host, type, count); single hosts can be allowed and blocked again there for that website. Exceptions for whole websites can be entered by hand. Rule changes only restyle the documents where something really changes.
> - **Per-site settings**: JavaScript, cookies, and pop-ups and redirects can be allowed or blocked for each website (an icon in the address bar shows blocked pop-ups and can allow them for the site; the pop-up blocker can also be turned off entirely under Privacy), in addition to location, microphone, notifications, autoplay and dark mode. The camera is not yet supported by the engine.
> - **Manage site data**: Settings → Privacy → "Website-Daten verwalten" shows for every website how many cookies and how much storage it uses, with search. Cookies, local storage and Cache Storage can be deleted per website or for all shown, also directly from the site menu (including subdomains). Cookies are found through an index by domain instead of going through all of them. Session cookies end with the browser, unless it restores the last session.
> - **Connection security**: The site menu shows how secure the connection is and shows the certificate details compactly right in the menu, with colored status, remaining validity and SHA-256 fingerprint. Unencrypted devices on the home network can be marked as trusted permanently, which removes the "Nicht sicher" warning.
> - **Certificates on the home network**: Valid certificates issued for another name (such as a NAS reached by its local IP) can be trusted specifically, until quitting or permanently.
> - **Fingerprinting protection**: Like in Brave, canvas and WebGL readouts get imperceptible noise per website and session, the graphics card and processor count are only named roughly; Global Privacy Control is on by default.
> - **Certificate Transparency**: Like in Chrome, the certificate of a public website must appear in at least two known CT logs, otherwise it is refused; secretly issued certificates stand out this way. Local addresses and explicitly trusted certificates are exempt. The log list updates itself daily, checked against Google's signature; the settings show its state.
> - **Unlock duration**: The unlock dialog asks how long the passwords stay unlocked (1 minute up to closing the browser); a lock in the toolbar shows the time left and locks with a click. Screen lock and sleep lock immediately, the banking window asks every time; the keys stay out of swap. On Linux the passwords can optionally be unlocked with a fingerprint or the system sign-in (polkit); if something it needs is missing, such as a running keyring, the reason is shown right below the switch. Windows Hello will follow.
> - **Private window**: pages only over HTTPS (as with HTTPS-Only), Cookies, storage, IndexedDB, Cache Storage, HSTS additions and permissions only in memory, no disk cache, no service workers, no history, no password saving, no session restore; everything disappears with the last private window.

> [!TIP]
> **Interface and usability**
>
> - **New tab**: Gradient, large clock, your own favorite tiles, search box of the chosen search engine and content blocker statistics. The gear icon shows and hides the areas.
> - **Link target as a card**: When the mouse is over a link, a small rounded card at the bottom edge of the page shows where it leads, with the domain highlighted.
> - **Profiles**: Settings → Profiles creates profiles with a name and color, opens, edits and deletes them. Deleted profiles go to the trash and can be restored.
> - **Consistent font**: Menus, drop-down lists, dialogs, pop-ups and the browser's own pages all use the same size.
> - **German interface**: Menus, dialogs, settings and all internal pages in German.
> - **Modern dialogs**: Creating and using passkeys, the master password and the security key PIN appear in modern dialogs with a subtly colored symbol (violet key, amber lock, turquoise security key).
> - **Update dialog**: "Nach Updates suchen" answers in a modern dialog with its own title bar, which shows the logo right before the name Dumango Browser in its middle, and with a subtly colored symbol: a green check mark when everything is up to date, a blue arrow with old and new version when an update is available, and a red notice with "Erneut versuchen" when the check failed.
> - **Downloads**: The about:downloads page lists downloads by today, yesterday and older, with a search and one card per file showing a subtly colored file type, size, source, time and progress bar. Open, show in folder, pause, resume, cancel and download again sit as icons on the card, copying the address and removing in the ⋮ menu; "Liste leeren" clears the finished entries, and the files stay.
> - **New tab with logos and weather**: The favorites show the current logo of their website, loaded fresh from the website. At the bottom right, a weather card shows the current weather of the chosen city in °C with a colored symbol, high and low, feels-like temperature, wind and a refresh button; the data comes free of charge and without an account from Open-Meteo, only after a city was chosen. Like in Brave, the search engine can be chosen right in the search box by clicking its logo; the choice, the city and the hidden areas are remembered.
> - **Ordered settings**: The categories follow a fixed order from General through Privacy, Passwords and Banking to Advanced and About; the settings open at General.
> - **Time zone**: Under Settings → General → Region you can choose the time zone in which websites and the browser's pages show times. The default is Europe/Berlin, or the system time zone on request.
> - **Tab groups**: Combine tabs into named, colored groups, collapse and expand them by clicking the group name, horizontally and vertically. Groups are saved with the session and restored after a restart.
> - **Recently closed**: The ten most recently closed tabs and windows right in the History menu.
> - **Import data**: On first start and in the settings, the browser imports bookmarks and history from Firefox, Chrome, Brave and Opera, also from Flatpak and Snap installations, and passwords from their CSV export file. For Firefox, Chrome, Brave and Opera the passwords also come over directly, without an export file: for Chrome, Brave and Opera the browser gets the key from the system keyring (via DPAPI on Windows), for Firefox from its key4.db; the passwords are stored encrypted right away. A Firefox with a primary password is detected; its passwords then come via the export file. The most recently used profile is imported.
> - **Service workers**: Registered service workers run with `install`, `activate` and `waitUntil`, control the pages in their scope and answer their requests through `fetch` events. Cache Storage persists in the profile, for pages and service workers alike, with the body, status and headers of the responses; it can be deleted with the site data, and private windows and the banking window keep it in memory only. Registrations persist in the profile too: after a restart the worker controls the pages of its scope again and answers their requests. Page loads go through the worker as well, so a web app loads its pages offline from its cache, on reload and for links within the website; the browser takes a page's content only from a process that has shown nothing but that website, and only if the profile has a registration of that website for the address. As in other browsers they are on for all websites, but not in private windows, in the banking window, in third-party embedded frames or for websites with blocked cookies; they can be turned off under Settings → Advanced. Checked with twelve large websites, including YouTube, WhatsApp Web, Element, Excalidraw and Squoosh. Pages and workers exchange messages via `postMessage` and the Clients API. `update()` fetches the script again and installs a new worker only if its content has changed; `unregister()` removes the registration together with its workers. Changed caches are saved in batches, only their new responses; single responses over 16 MB stay in memory, so the browser stays smooth. Responses the server marked `no-store` (for pages also `no-cache` or a reload) are never shown out of date from a worker's cache; the browser fetches them from the network and uses the worker's answer only without a network, so offline apps keep working. A worker may finish its work for 10 seconds after its page reloads, so its cache updates are kept, and a website's new worker scripts arrive by themselves as its pages load (soft update). Each website may keep up to 1 GB in its caches. Deleting a website's data stops its worker at once, without a restart.
> - **IndexedDB**: A website's databases stay in the profile, with their version, object stores, indexes, records and the counter for generated keys. After every committed write transaction the browser stores the changed databases together shortly after; deleted databases disappear from the profile too. Private windows and the banking window keep them in memory only, and they can be deleted with the site data. Databases over 64 MB and those of workers stay in memory.
> - **Storage partitioning**: Embedded third-party sites, such as trackers in frames, get their own local storage, session storage, IndexedDB and Cache Storage for each site that embeds them, so they cannot recognize users across sites. "Website-Daten löschen" also removes what third-party frames stored on the site.
> - **Protection from tracking through addresses**: Links lose tracking parameters such as utm_*, fbclid or gclid, click redirects of Google, Facebook, YouTube and others are skipped, other sites see only the origin as the referrer, and BroadcastChannel is partitioned per site. The fingerprinting protection also adds noise to audio readbacks and shows pages only common fonts.
> - **Bars like in Brave**: A home button next to reload, the bookmarks bar with favicons and folders visible by default, compact tabs with "+" right next to them. The start page of the home button can be set under General → Start (new tab or an address of your own), and the button can be hidden. When the protection and filter lists update, a progress bar and a status line per list show what happens. The settings are sorted into the groups Basics, Protection and System. The search engines show their colored logos, shipped with the browser instead of loaded at runtime.
> - **Menu button with the Dumango mark**: At the top left, the menu button shows a "D" in violet with an orange mango leaf, clear even at small sizes and in lighter shades in the dark theme.
> - **Favicons in the settings**: The lists of websites (content blocker, passwords, passkeys, website data) show each site's favicon, from the local history, without asking the site.
> - **Call from the new tab**: The card "Anruf starten" opens a voice call with chat in Jitsi Meet, without an account, in a room with a random name or one of your own; an invitation link joins that room. Afterwards the link can be copied or sent by e-mail. An optional room password: once you sign in as the host with Google or GitHub in the call, the browser sets the password and turns the lobby on; the invitation never contains the password, which can be copied separately. The camera is not supported yet, and the card can be hidden in the new tab.
> - **Push subscriptions**: Websites can subscribe to push messages through `registration.pushManager` (`subscribe()`, `getSubscription()`, `unsubscribe()`, `toJSON()`), with the notification permission and a valid server key. The browser keeps a connection to Mozilla's push service for this, only while there are subscriptions and automatic connections are allowed under Privacy; subscriptions and their keys are stored encrypted in the profile. Messages reach the service worker as a `push` event, which shows notifications from them; a click on one reaches it as `notificationclick` and may open a window, such as the right chat. Without an open page of the website, the browser starts a hidden, empty document of the website for this, which loads nothing from it and only runs the service worker, and closes it 30 seconds after the last message. Settings → General → Push messages turns push messages off entirely and removes subscriptions; a website that loses the notification permission loses its subscription too, and each website gets at most 120 messages an hour.
> - **Websites as apps**: Pages with a web app manifest can be installed as an app through an icon in the address bar. The app opens in a window of its own without tabs or address bar, appears in the Linux application menu, and links leading out open in the browser. Manage and uninstall under Settings → General → Installed apps; the Start menu entry on Windows follows.

> [!NOTE]
> **Reading and bookmarks**
>
> - **Reader view**: Articles in calm typography with whole sentences and clean paragraphs, offered only for recognisable articles, with light, sepia and dark mode, seven font sizes and reading time. Open it via the icon in the address bar or <kbd>Ctrl</kbd>+<kbd>Alt</kbd>+<kbd>R</kbd>. The page's scripts and styles are never taken over.
> - **Reading list**: "Zur Leseliste" in reader view saves the article text in the profile, so it can be read later even without an internet connection. `about:readinglist` (History menu → Leseliste anzeigen) lists all articles with search, an unread/read filter and removal.
> - **Modern bookmarks menu**: A searchable tree view with favicons and expandable folders instead of nested submenus.
> - **Duplicate bookmarks**: Finds bookmarks that lead to the same page, shows before merging which stay and which are removed, and takes over missing titles. Folders can be moved by drag and drop in the bookmarks manager.
> - **Back without waiting**: A back/forward cache keeps the three most recently left pages of a website frozen in memory for up to ten minutes. Going back or forward shows them instantly and exactly as they were left. Pages with frames, unload handlers, open connections or "no-store", as well as private windows, are left out.

> [!NOTE]
> **Project and updates**
>
> - **Report bugs on Codeberg**: The feedback menu opens a prefilled issue in this repository.
> - **Own update check**: New versions are found through the release list of this repository. The list is signed, expires and cannot be rolled back to an older state; packages come with a checksum and signature, RPM packages additionally with a built-in GPG signature that rpm and dnf check themselves.
> - Bookmarks open in a new tab (an empty new tab takes them itself).
> - **Cookies encrypted**: the values of the cookies that keep you signed in to websites are sealed with AES-256-GCM in the profile; the key is in the system keystore.
> - **Banking sites recognized** (138 banks, payment services, crypto exchanges and ELSTER, plus patterns for regional savings and cooperative banks): typing the address of a bank or PayPal in a normal window asks in a dialog whether to open it in the banking window ("Im Banking-Fenster öffnen", "Hier fortfahren", "Nicht mehr fragen für diese Seite"); the address field of such sites is a quiet red. Recognized only from the shipped list and your own banks, without any network lookup.
> - **Favorites like Brave**: up to 12 tiles in two rows of six, reorder by dragging, edit with the pencil, names without "www."; a switch between "Favoriten" and "Häufig besucht" (from the local history).
> - The "Suche nach Updates" dialog shows a softly turning ring while it searches (still dots with reduced motion).
> - **Browser update in the settings**: a section of its own with the installed version, "Jetzt nach Updates suchen", when the browser last looked, and how often it looks by itself (hourly, every 4 hours, daily, every 2 days, weekly or off). A new version opens the update dialog. When Codeberg is slow, the check tries three of Codeberg's addresses of the signed list one after another.
> - **One-click update** (Fedora/RPM, from 2026.48.131): "Nach Updates suchen" offers "Jetzt installieren", downloads the RPM from this repository's [releases](https://codeberg.org/msdong/Dumango_Browser/releases), checks its size and SHA-256 against the signed list and installs it after one password prompt; "Neu starten" then restarts the browser with all windows and tabs. A package that does not match is deleted and nothing is installed. Windows follows with the Windows build.

### Security

> [!IMPORTANT]
> - **Sandbox escape fixed:** A document embedded through a sandbox without scripts could still run script via a `javascript:` link in a pop-up. Dumango Browser now respects the sandbox of the initiator.
> - **`--disable-sandbox` only in developer builds:** Release builds can no longer be started without the process sandbox. The environment variable `LADYBIRD_SANDBOX_DEBUG` does not change their sandbox either.
> - Additional sandbox tests from the Web Platform Test suite.
> - Automated tests check with every build that a taken-over renderer on Linux can neither read files nor reach the network or other programs, and that random messages from renderers crash no other process; fuzzers for these messages come along.

### Bug fixes

> [!NOTE]
> - The statistics on the new tab page stand uniformly in one row and no longer wrap.
> - The statistics and weather tiles on the new tab page are the same size and aligned.
> - The three cards at the bottom of the new tab (statistics, call, weather) are small, quiet widgets at the bottom left: translucent and compact, small heading, large numbers, everything else subdued; all three are the same size.
> - The password import asks for the master password when the password store is locked instead of giving up.
> - "Öffnen" for passwords and passkeys in the privacy settings opens the passwords again.
> - The password list shows colored tiles per website, a search with the number of matches, and loads 25 entries at a time; the unlock field only appears when the passwords are locked.
> - The "Als Phishing melden" dialog has the modern dialog design with a shield symbol and address chip.
> - The connection status at the top of the site menu no longer wraps needlessly.
> - Crash when restoring several tabs after a crash and with the update notice fixed (German umlauts in the text).
> - Static position of fixed-position elements after moving an ancestor corrected.
> - `Accept-Encoding` in the usual browser order, so no faulty server caches apply.
> - `Cache.matchAll()` rejects promises correctly in a task.
> - Bookmark import and export as HTML repaired.
> - Faster closing of windows with many restored tabs.
> - No more tab crash when a page ends a worker that used IndexedDB; closing right after start and restoring sessions with background tabs work reliably.
> - On Linux the first window appears about twice as fast, as the graphics drivers already load while the browser starts.
> - **Spell checking on Linux**: locally with the system's dictionaries (Enchant), German and English mixed, with corrections in the context menu.
> - **Translating pages on Linux**: locally with Bergamot, the engine Firefox translates with; the browser downloads and checks the language models when needed, and the text of a page never leaves the computer.
> - **Address autofill**: saved addresses (encrypted like the passwords) fill order and contact forms when picked.
> - **DNS over HTTPS**: Cloudflare, Quad9, Mullvad or your own server, so the names of the sites you visit are resolved encrypted.
> - **Password backup**: export and import as a file, encrypted with a password of its own (Argon2id and AES-256-GCM), also as a password-protected Bitwarden file and, after a warning, as unencrypted CSV.
> - The phishing lists load in half the time at startup.
> - The phishing lists load at the start from a checked index instead of being parsed every time.
> - New tabs start sooner: the content blocker loads a ready index of its filter lists instead of parsing them again in every tab process.
> - **Screenshots**: The icon on the right of the address bar captures the visible part, the whole page including what lies further down, or an area dragged out on the page. It always asks where to save the file, and in a private or banking window it leaves no trace of where it went.
> - The first pages after a start draw sooner, as the browser keeps the compiled graphics shaders in the profile cache.
> - Large sessions start their pages one after another, the visible one first, instead of all at once.
> - The session is saved in one step, and an exit only counts as clean once everything is really saved.
> - A hung page no longer holds up closing a window; after five seconds without an answer it closes anyway.
> - The address field searches the history about four times as fast.
> - Pages wait at most 10 instead of 30 seconds for a cache entry that another request is writing.
> - With hidden tabs the browser wakes up less often while enough memory is free, which saves power.
> - Service worker caches are saved one response at a time instead of whole each time; large offline apps keep their caches across restarts.
> - 4K videos keep at most 128 MB of frames decoded ahead instead of up to 400 MB.
> - The new tab page is lighter: the clock updates once a minute and only while seen, the weather is fetched once for all tabs.
> - Crash when leaving full screen on pages with content from other websites fixed.
> - The update dialog and other own dialogs have rounded corners.
> - The address field's context menu has quiet icons, keyboard shortcuts and "Adresse kopieren".
> - WebAuthn: `PublicKeyCredential.getClientCapabilities()` from WebAuthn Level 3.
> - **One-click update** (Fedora/RPM): "Nach Updates suchen" downloads the new version, checks it against the signed release list (size and SHA-256) and installs it after one password prompt; then "Neu starten".
> - New tab: Statistiken on the left, Anruf in the middle, Wetter on the right.
> - **Passkeys right in the username field** (conditional mediation): sites such as Google or GitHub offer their passkeys in the sign-in field's dropdown, beside saved passwords and a security key.
> - **Identifies as Chrome** (as Brave does): no more warnings about unknown browsers, a smaller fingerprint; Settings → Advanced → "Als Ladybird zu erkennen geben" turns the Ladybird name back on.
> - `navigator.userAgentData` (Client Hints) matching the browser identification, only with values that already follow from the frozen User-Agent string.
> - **Seite funktioniert nicht…** (help menu and context menu): saves a description, screenshot, address, the page's error messages and the browser configuration locally in a folder under Downloads, without sending anything.
> - IndexedDB transactions of several tabs of one web app run one after another as the standard requires; Gmail in several tabs no longer loses deleted messages.
> - "Leave this page?" only appears after real interaction with the page: Ctrl, Shift or Alt on their own and browser shortcuts such as F5 or Ctrl+R do not count.
> - The Orca 51 screen reader (Fedora 45) is fully supported: structural navigation and reading work again, including link texts in paragraphs.
> - The ad blocker no longer hides responsive images (`<picture>`) by mistake.
> - Ctrl+click in the bookmarks menu opens in a background tab; the bookmarks menu opens quickly even with large collections.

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
    perl-Time-Piece pulseaudio-libs-devel qt6-qtbase-devel qt6-qtpositioning-devel qt6-qttools-devel \
    qt6-qtwayland-devel rpm-build tar unzip xcb-util-wm-devel zip zlib-ng-compat-static
```

Debian and Ubuntu:

```bash
sudo apt install autoconf autoconf-archive automake build-essential ccache cmake curl fonts-liberation2 git \
    glslang-tools libdrm-dev libgl1-mesa-dev libncurses-dev libpcre2-dev libpulse-dev libtool libwayland-dev libxcb-icccm4-dev \
    nasm ninja-build pkg-config python3-venv qt6-base-dev qt6-positioning-dev qt6-tools-dev-tools qt6-wayland tar \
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
git clone https://codeberg.org/msdong/Dumango_Browser.git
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
`dumango-browser-2026.48.135-1.fc45.x86_64.rpm`, and replaces an older `ladybird` package by itself. Without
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
RPM packages for Fedora are also on the [releases](https://codeberg.org/msdong/Dumango_Browser/releases) page, each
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

On Windows, Dumango Browser runs in WSL2, the Linux subsystem of Windows; there is no Windows package of its own yet.

1. Set up WSL2 with Ubuntu: run `wsl --install -d Ubuntu` in a command prompt as administrator, restart the computer
   and create a user in Ubuntu.
2. In Ubuntu, follow the steps above for **Debian and Ubuntu**, from the prerequisites to the installation.
3. Start the browser in Ubuntu with `dumango-browser`. On Windows 11 its window appears right on the desktop.

The banking window becomes available on Windows only once the renderers there have a sandbox of their own.

## Contributing

Bug reports and improvements are welcome:

- **Report bugs:** [Issues on Codeberg](https://codeberg.org/msdong/Dumango_Browser/issues)
- **Contribute code:** Pull requests on Codeberg

Bugs that also affect the original belong to [Ladybird](https://github.com/LadybirdBrowser/ladybird) as well.

## License and origin

Dumango Browser is a fork of **Ladybird** and, like the original, is licensed under the [BSD-2-Clause license](LICENSE). All copyright notices of the Ladybird and SerenityOS developers are preserved. Many thanks to the Ladybird team for the great foundation.

"Ladybird" is a name of the Ladybird Browser Initiative. Dumango Browser is an independent project and is not affiliated with the Ladybird Browser Initiative.
