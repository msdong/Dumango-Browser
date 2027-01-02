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
  License: <a href="LICENSE">BSD-2-Clause</a> · Platform: Linux and Windows · Based on: Ladybird
</p>

---

> [!IMPORTANT]
> **Dumango Browser is a fork of [Ladybird](https://github.com/LadybirdBrowser/ladybird).** It is based on the source code of the Ladybird project, but is developed independently and is not an official product of the Ladybird Browser Initiative. Dumango Browser is fully open source under the BSD-2-Clause license.

## What is Dumango Browser?

Dumango Browser is a **modern fork of [Ladybird](https://ladybird.org)**, the truly independent web browser with its own engine built around web standards. Dumango Browser takes over Ladybird's engine and multi-process architecture and adds features for everyday use: reader view, HTTPS-only mode, a better content blocker, a modern bookmarks menu and a fully German interface.

Dumango Browser is **fully open source**. All source code, all resources and the build system are in this repository; there are no proprietary parts and no telemetry.

> [!NOTE]
> Dumango Browser is in **beta**. Like Ladybird, it is still in development; expect bugs and missing features.

## Install

Ready-made packages exist for Fedora, Ubuntu and Windows. You do not have to build anything: download the file, open
it, done. All files are on the page **[Download the latest version](https://git.dumango.com/msdong/Dumango_Browser/releases/latest)**
(mirror: [Codeberg](https://codeberg.org/msdong/Dumango_Browser/releases/latest)). Further down on that page, click
the file for your system:

- **Fedora 45 or newer:** `dumango-browser-<version>-1.fc45.x86_64.rpm`
- **Ubuntu 26.04 or newer, Linux Mint 23 or newer:** `dumango-browser_<version>-1~ubuntu26.04_amd64.deb`
- **Windows 10 or 11 (64-bit):** `dumango-browser-<version>-win64.exe`

You do not need the files ending in `.sha256` and `.asc`; they only serve to check that the download is unchanged.

### Fedora

1. Download the `.rpm` file. It ends up in your **Downloads** folder.
2. Double-click the file. **Software** opens; click **Install** and enter your password.

Prefer the terminal? Open a terminal and type (you will be asked for your password):

```bash
sudo dnf install ~/Downloads/dumango-browser-*.rpm
```

### Ubuntu and Linux Mint

1. Download the `.deb` file. It ends up in your **Downloads** folder.
2. Double-click the file. The **App Center** (Ubuntu) or the **Package Installer** (Linux Mint) opens; click
   **Install** and enter your password.

Prefer the terminal? Open a terminal and type:

```bash
sudo apt install ~/Downloads/dumango-browser_*_amd64.deb
```

If there are several versions in your Downloads folder, delete the old ones first, or the terminal does not know which
one you mean.

### Windows

1. Download the `.exe` file and double-click it.
2. Windows probably shows "Windows protected your PC", because the installer is not signed yet. Click **More info**
   and then **Run anyway**.
3. Answer **Yes** when asked whether the app may make changes, and follow the installer with **Next**.

The first start can take over a minute, because Windows Defender scans the new program files; a small window
"Dumango Browser wird gestartet …" shows this.

**Code signing policy:** Free signing of the Windows installer through the SignPath Foundation is being applied for.
How signed releases are made, who approves them and which connections the browser makes is described in the
[code signing policy](Documentation/CodeSigningPolicy.en.md).

### Afterwards

Dumango Browser is in your applications menu or Start menu. It updates itself: menu → "Nach Updates suchen…" →
"Jetzt installieren". Bookmarks, passwords and settings are kept.

To remove it: on Fedora `sudo dnf remove dumango-browser`, on Ubuntu and Linux Mint `sudo apt remove dumango-browser`,
on Windows Settings → Apps → "Dumango Browser" → Uninstall. Your profile with all its data is kept.

## Improvements over Ladybird

### New features

Grouped by area, each area in its own color.

> [!IMPORTANT]
> **Security and privacy**
>
> - **Banking window**: A separate, sealed-off profile for online banking with a green frame: HTTPS only, no extensions, no history, cookies only in memory, every website in its own process. On Windows with its own Start menu entry and a full sandbox. When a bank opens in a normal window, the browser asks whether it should open in the banking window, in a private window or in the tab.
> - **Banking window hint**: When you open a bank or payment service in a normal tab, a bar offers the banking window; detection runs only on the device.
> - **Bank site detection**: 145 banks, payment services, crypto exchanges and ELSTER plus savings and cooperative banks; look-alike addresses do not count as banks, and the dialog warns about them.
> - **HTTPS only**: On by default; the browser asks before loading an unencrypted page.
> - **Phishing and malware protection**: Known addresses (Phishing.Database, OpenPhish, URLhaus) are checked locally and blocked, also after redirects; the lists come with the browser, so even the first start is protected, and the settings warn about outdated lists. On top, a free online check with Quad9 without key or account, where only the name of the website leaves the device (can be turned off); the banking window checks every redirect this way before following it. Optionally Google Safe Browsing with your own key as well.
> - **Protected browser pages**: Websites cannot open the settings or whole pages from `data:` addresses; the address bar hides credentials in addresses.
> - **Safe download names**: Deceptive control characters and names forbidden on Windows are removed; downloads carry the Mark of the Web. File names a server sends in a legacy encoding keep their accented letters, as in Firefox.
> - **Password manager**: Saves and fills sign-ins, only on HTTPS and into visible fields, encrypted in the profile, optionally with a master password (Argon2id); generates strong passwords and saves a suggested one by itself when the form is sent, export and import also as a Bitwarden file. The picker only appears after you click into the field. As in Brave it asks after signing in whether to save or update the account's name and password, both of which can be corrected first; "Später" puts the question behind a key in the address bar. Sign-ins by script without a form are noticed too, as are forms built with Angular, React and Vue, in shadow DOM, in frames of the same origin and sign-ins in steps.
> - **Unlock duration**: You choose how long passwords stay unlocked; screen lock and standby lock them at once, and on Linux they also unlock with a fingerprint.
> - **Check passwords for breaches**: On request via Have I Been Pwned; only 5 characters of a hash leave the device.
> - **Passkeys and security keys**: Passkeys encrypted in the profile, also offered right in the sign-in field; YubiKey and other FIDO keys with a PIN prompt on every website. Canceling with `AbortSignal`, the WebAuthn signal methods and the JSON helpers as the standard has them.
> - **Content blocker**: on from the first start; EasyList and the uBlock Origin lists with scriptlets, placeholders and procedural filters; `$removeparam` rules take tracking parameters out of navigations, frames and images as in uBlock Origin; "Element blockieren…" hides elements for good, and a counter shows what was blocked.
> - **Reject cookie banners automatically**: With the built-in Consent-O-Matic rules for more than 200 providers, nothing loaded later.
> - **Per-site settings**: JavaScript, cookies, pop-ups, notifications, location, camera, microphone, autoplay and dark mode per website, right in the site menu.
> - **Your own location**: Websites that may use your location can get an exact place you set yourself, even on computers without GPS. It stays on the device.
> - **Camera and screen sharing**: Only with permission, with an icon in the tab, revocable at any time; screen sharing only after a click and with a prompt every time. Pages can read the state with `navigator.permissions.query` (also `push` and `display-capture`). Video calls with VP8 and VP9.
> - **Manage site data and clear on exit**: View and delete cookies and storage per website; on request the browser clears cookies, cache and history on exit, with exceptions per website.
> - **Connection security and certificates**: The site menu shows certificate details; Certificate Transparency as in Chrome; the outdated DHE key exchange is no longer offered, as in Firefox; like Firefox, Dumango recognizes revoked certificates through Mozilla's signed CRLite filters, without telling anyone which sites you visit; devices in the home network can be trusted on purpose.
> - **Fingerprinting and tracking protection**: Noise for canvas, WebGL and audio, Global Privacy Control, tracking parameters removed from links, storage of embedded websites partitioned per website; an embedded website (a login or a comment box, say) gets its own cookies only when you allow it through the Storage Access API, for 30 days or until you quit. As in Firefox, a sign-in provider (Microsoft for Teams and SharePoint, say) that you just signed in with and that sends you back to the website gets its cookies there automatically, for that one website only; so does a silent sign-in without a click, if you signed in with that provider yourself within the last 45 days.
> - **WebRTC IP protection**: Pages without camera or microphone permission see random mDNS names instead of local addresses, also not as the related address (`raddr`) of other candidates, and WebRTC uses only the default route's connection for them, which behind a VPN is the tunnel. To keep the public address out of WebRTC too, turn on the strict WebRTC IP protection under Privacy in the settings: such connections then go through relay (TURN) servers only.
> - **Encrypted cookies**: Cookie values are sealed with AES-256-GCM in the profile.
> - **Private window**: Everything in memory only, HTTPS only, no history; the private session ends with the last private window, together with its closed tabs, downloads list, pop-up exceptions, cookies and site data. Service workers run in private windows too, in memory only and without push. The new tab page shows no most visited sites from the normal history. Saved sign-ins and addresses can be picked in private windows (can be turned off), without leaving traces in the profile.
> - **Sync**: Bookmarks, passwords, settings and reading list end-to-end encrypted through a folder or WebDAV, with no account and no Dumango server.
> - **DNS over HTTPS**: Cloudflare, Quad9, Mullvad, your own server or a DNS server in your home network such as Pi-hole.

> [!TIP]
> **Interface and usability**
>
> - **New tab**: Clock, search field, favorites with current logos, content blocker statistics, weather (Open-Meteo) and a card for video calls with Jitsi Meet; every area can be hidden.
> - **Toolbars like Brave**: Home button, bookmarks bar with favicons, compact tabs, menu button with the Dumango mark.
> - **Fonts like Brave**: On Linux pages without fonts of their own and `serif`/`sans-serif` text appear, as in Brave and Chrome, in Times New Roman and Arial or their metric-compatible system fonts (Liberation Serif and Sans), sizes 16 px and 13 px for monospace; on Windows in Times New Roman, Arial and Consolas. Settings › Appearance › Fonts chooses, as in Brave, the font size, the standard, serif, sans-serif and fixed-width fonts and the fixed-width size, with previews; open pages take changes over at once. Only system fonts are used.
> - **Modern dialogs and cards**: Permission requests, website messages (`alert`, `confirm`, `prompt`), passkeys, updates, error and crash pages and every dialog of the settings in one style, light and dark: a small section symbol, only as tall as needed, a question before „remove all“.
> - **Downloads**: about:downloads with compact rows grouped by day, file type and status symbols in light and dark, search (also with / or Ctrl+F), progress, speed and time left; like Chrome and Brave it has no pages to click through: the list loads more while scrolling and stays fast with thousands of entries; like Brave the download history survives restarts and updates (private and banking windows keep nothing, „Browserdaten löschen“ removes it); its own settings section for the download folder. The downloads panel in the toolbar lists the last 30 downloads of the session in a list that scrolls on its own.
> - **Ordered settings**: Fixed order, colored icons, a short description for every setting, with search.
> - **Tabs**: Tab groups, recently closed tabs in the history menu, fast start with pinned tabs (background loading only while memory allows, also in memory saver "Maximal"), restore after a crash. As in Firefox the window never waits for a page to be set up: clicking quickly through tabs that have not loaded highlights the chosen tab at once, only the tab one stops at loads, and pointing at a tab already starts the network process of its site.
> - **Memory saver**: Unloads tabs you have not looked at for a while in four levels as in Chrome, and pinned tabs last when memory runs short (after one hour in "Maximal"); tabs playing sound, downloading or holding input stay loaded; as in Brave a tab may use at most 4 GB, and a hidden tab that keeps a processor core busy is unloaded, even if it never finishes loading, while tabs that have to stay loaded because they hold input or may show notifications (such as webmail) are slowed down to about a tenth of a core until you look at them again (should a tab reach the memory limit, it loads again once on its own); clicks stay reliable in every tab, even when the release of a mouse button never reaches the page (tab switch, popup, context menu), and a quick HTTP/2 PING detects dead connections that have been quiet for long, so a click does not hang. Freed memory really goes back to the system after a second, and the Compositor lets go of text caches and unused GPU buffers after a minute without drawing; the Compositor and the window process then also give the free memory of Qt, Skia and the GPU driver back to the system, so long sessions stay lean. Scripts that build lists, video, audio, object or details elements outside the document for a long time without a break no longer hold on to their memory until they finish, and the network process no longer grows with every visited page. Free memory also goes back to the system where it lies between memory still in use, and all tabs share a single copy of the filter lists that none of them can change.
> - **Connections stay open**: As in Firefox and Chrome, all tabs of a site share one connection pool, separate for each site and never shared between private and normal windows; opening a page again does not wait for a new TLS handshake (the answer starts after about 45 instead of 120 ms), and no tab waits for another tab's connections.
> - **Back without waiting**: Recently left pages appear at once when you go back.
> - **Typing without lag**: A key press shows as soon as the page has drawn it, not at the next display refresh. Spelling markers, shadows of text fields and scroll-driven animations now cost next to nothing per key; on chatgpt.com the delay drops from 45 to 21 ms (Firefox in the same measurement: 38 ms), and pages with such animations no longer redraw 60 times a second while idle.
> - **Profiles**: Your own profiles with name and color; deleted ones can be restored.
> - **Autoplay**: Videos and sound start only after a click in the page, with exceptions per website.
> - **German interface**: Menus, dialogs, settings, internal pages, forms and dates in German, with hyphenation.
> - **Import data**: Bookmarks, history and passwords from Firefox, Chrome, Brave and Opera.
> - **Extensions**: extensions from the Chrome Web Store (by their link, or the „Zu Dumango hinzufügen“ bar on the store page), only with a valid store signature and checksum (older ones such as Google Translate or Adblock Plus too), updated automatically, with updates that ask for new rights waiting for consent; a right-click menu on their buttons as in Brave (options, pin, turn off, remove). Also Firefox and Chrome extensions from a file, with their own process for the background page and only the permissions they have; Manifest V3 background with `importScripts()`, scripts in the page world, real notifications on Linux and Windows, optional permissions only after asking (revocable at any time) and popups sized to their content. A puzzle menu in the toolbar to open and pin them (pinned buttons that do not fit beside a readable address field move into it, as in Brave), unpacked folders for developers with reload, and signed CRX files are verified and keep their Chrome ID. Filter rules (`declarativeNetRequest`) as in Chrome, so uBlock Origin Lite and other filter extensions block ads and trackers, from one shared table cached on disk without slowing the start; never in private windows or the banking window.
> - **Websites as apps**: Web apps can be installed and open in their own window.

> [!NOTE]
> **Reading and bookmarks**
>
> - **Reader view and reading list**: Articles in calm typography, light, sepia or dark; the reading list keeps them for reading offline.
> - **Bookmarks**: Searchable bookmarks menu, arranging with the mouse, merging duplicate bookmarks.
> - **PDF in the tab**: Built-in viewer (pdf.js) for paging, searching, highlighting and signing.
> - **Print preview**: The page as it will be printed, to the printer or as a PDF.
> - **Page translation and spell checking on Linux**: Locally with Bergamot and the system dictionaries; nothing leaves the computer.
> - **Little helpers**: Screenshots, a QR code for the page, calculator and units in the address bar, address autofill.

> [!NOTE]
> **Web platform**
>
> - **Service workers**: Web apps run offline, with Cache Storage, navigation preload (passing all WPT tests, including broken bodies, redirects without a target and resource timing), push messages and notifications (when push messages are switched off and a site that may notify wants to subscribe, the browser asks whether to switch them on); messages between page and worker arrive as `ExtendableMessageEvent`, and windows are `WindowClient` objects with `navigate()` and `focus()`; answers of a worker stream to the page, so server-sent events, long polling and large downloads work through the worker. Pages of other sites embedded in a page get service workers of their own, as in Firefox, Chrome and Brave, kept apart per embedding site and without access to its data. Checked with the web platform tests and large websites. Even caches of several hundred megabytes, as Teams or ChatGPT keep, open without holding up the browser: tabs keep scrolling and responding meanwhile.
> - **WebRTC**: `RTCRtpSender.getCapabilities()` and `RTCRtpReceiver.getCapabilities()` name the supported codecs; data channels have an `RTCSctpTransport` with `maxMessageSize` and state events, so web apps such as Threema Web can hand their connection over to WebRTC; new data channels know their `id` right away as RFC 8832 describes; TURN servers also work over TCP and TLS (`turn:…?transport=tcp`, `turns:`) on networks that let no UDP through; after gathering, `localDescription` holds every ICE candidate and `a=end-of-candidates`, so apps without trickle ICE connect too, each candidate names its media section (`sdpMid`), and `RTCIceCandidate` shows the type, protocol, address, port and priority of its candidate line.
> - **Tasks by priority**: `scheduler.postTask()` with the priorities user-blocking, user-visible and background, a delay and cancelling through `AbortSignal`, and `scheduler.yield()`, with which long scripts give the browser time for input and rendering in between, in pages and workers. With `TaskController` and `TaskSignal` the priority of waiting tasks can be changed later.
> - **Recording, image export and forms**: `MediaRecorder` records the microphone, the camera, screen sharing and Web Audio as WebM (Opus, with video VP8), with timeslices, pause and resume; canvas also saves WebP (`toDataURL`, `toBlob`, `convertToBlob`, lossless or with a quality level); `:in-range` and `:out-of-range` for number, date and range fields; `navigator.storage.persist()` keeps a site's data for good; `canvas.captureStream()` films a canvas as a video track for `<video>`, `MediaRecorder` and WebRTC; `navigator.getBattery()` shows every page a full battery on mains power, so the battery cannot identify a user.
> - **Screen stays on**: `navigator.wakeLock` keeps the screen awake while the page is visible (for recipes or presentations, say); while a video plays the screen stays on, and while a page plays sound the computer does not go to sleep, on Linux and Windows.
> - **Moving text (`<marquee>`)**: The old element that many sites still use moves with all attributes of the HTML standard (`behavior`, `direction`, `loop`, `scrollamount`, `scrolldelay`, `truespeed`) and `start()`/`stop()`. The compositor process runs the movement, so it stays smooth while scripts keep the page busy.
> - **Responsive while the disk is busy**: A thread of its own writes what pages store (web storage, caches, cookies, files, downloads); clicks, reloads and closing do not wait for the disk, and everything left is still saved when the browser ends.
> - **Faster JavaScript**: Private fields and methods (`#x`) run as fast as ordinary properties in the JIT; JetStream raytrace with private fields takes 59 % less time, regular expressions (OfflineAssembler) 37 % less, promise chains (doxbee-promise) 28 % less, promises resolved with other promises another 21 % less, async generators (`for await`) 8 % less, and promise jobs in web pages cost half as much (doxbee-promise in the browser 2.1 times as fast); many new documents (`DOMParser`) and text replacements in templates with characters outside Latin-1 are faster; `putImageData()` on small canvases is three times as fast; calls of Emscripten WebAssembly exports from JavaScript are much faster (JetStream richards-wasm +35 %), and `getImageData()` right after `putImageData()` on opaque canvases no longer waits for the Compositor; a canvas read right after the browser starts gives its real pixels instead of empty ones; `await` resumes async functions directly (async-fs in the browser +77 %, doxbee-async +30 %), calls from JavaScript into compiled WebAssembly jump straight into the compiled code without going through the interpreter (richards-wasm another +40 %), and the RPM packages are built with link-time and profile-guided optimization (JetStream overall +4 %, Speedometer +3 %), which covers the parts of the engine written in Rust as well (another +12 % and +18 %); `str.match(re)` goes straight to the matcher (OfflineAssembler 34 % less time), regular expressions skip positions where no match can start (js-tokens 17 % less time); classes with fields or private methods set them up right in the constructor's code, so the JIT can inline them (raytrace with private fields takes another 40 % less time, with public fields 23 %); the check `#x in obj` is about nine times as fast thanks to an inline cache, and microtasks and promise jobs in web pages need no allocations of their own; lists with form controls that are rebuilt with `innerHTML` again and again no longer get slower with every update and no longer hold on to memory. `Array.prototype.sort()` without a comparator is about five times as fast, an array that is sorted already or in reverse takes only one comparison per element, and with a comparator the sort calls it less often. Creating elements and setting attributes (`innerHTML`, `createElement()`, `className`, `setAttribute()`) runs about 6 % fewer instructions. The garbage collector no longer lets the heap grow to its ceiling: JavaScript with many short-lived objects needs 40 to 80 % less memory (raytrace 107 instead of 576 MB), and raytrace runs 9 % faster. Cookie banner detection is about 15 times faster, as are selector queries with long lists. A change inside one entry of a long list lays out only that entry again instead of the whole list (16 times faster with 3000 entries), as long as it keeps its size. Like Firefox, Dumango ships the intermediate certificates of the CCADB, so sites with an incomplete certificate chain, such as Let's Encrypt's new YR1/YR2 chain, load securely. Objects with many properties (constructors with more than 64 `this.x = …` or class fields) stay fast (JetStream gbemu 3.7 times, threejs 1.6 times as fast, much less memory with many such objects), DOM getters and setters run directly from compiled code in inlined functions too (`firstChild` 13 times as fast), and object spread (`{x, ...o}` four times as fast) and `f(...a)` calls are faster. Repeated visits show pages sooner (first content 25 % earlier on BBC, 16 % on Spiegel, and since 2026.49.17 another 11 % or so on BBC), stored web fonts are there for the first layout already (first content on Spiegel in half the time), and servers that advertise HTTP/3 but do not answer over it no longer hold a page up for two seconds.
> - **Benchmark comparison**: `Meta/browser-benchmarks.py` measures Speedometer, JetStream and MotionMark in Dumango, Firefox and Brave with fresh profiles and several runs, with median and spread per release. As of 2026.48.187: 46 % of Firefox in Speedometer, 42 % in JetStream, 138 % in MotionMark; as of 2026.48.201: 43 % in Speedometer, 42 % in JetStream; as of 2026.49.13: 44 % in Speedometer, 45 % in JetStream.
> - **Popover hints**: `popover="hint"` (tooltips and hints) follows the current HTML standard: a hint no longer closes unrelated menus, a menu inside a hint stays open, and clicks outside close menus and hints consistently.
> - **No false devtools alarms**: like Firefox and Chrome, `console.table()` only builds a table for attached developer tools, so anti-devtools scripts in video players no longer take the browser for "devtools open" and no longer jump back to the previous page (for example filmpalast.to).
> - **Storage**: IndexedDB and the private file system OPFS stay in the profile, separate per website.
> - **Interactive content in ChatGPT**: Widgets, sliders and graphics that ChatGPT creates in answers appear as in Firefox and Brave. A worker from a data: or blob: URL now also starts in a frame that its server isolates with the CSP `sandbox` directive; a worker with its own CSP sandbox is still blocked.
> - **Many workers**: As in Firefox a site may have up to 512 workers; a page process runs 64 at once, and further ones wait until one ends instead of failing.
> - **Graphics in workers**: `OffscreenCanvas` with WebGL in workers also works on the very first start with a new profile, while the graphics process is still starting.
> - **Fast graphics**: Canvas pages that read back often run in memory as in Chrome, and `getImageData()` after `putImageData()` or after `drawImage()` at the image's own size skips the round trip to the Compositor, translucent pixels included (MotionMark Images needs less than a third of the former time per frame, `putImageData()` converts with SSE2/AVX2 and sends small blocks inside the command stream); the HTTP cache picks its own size.

> [!NOTE]
> **Project and updates**
>
> - **Signed updates**: The update list is signed and packages are verified; installed with one click on Fedora, Ubuntu, Mint and Windows. If git.dumango.com cannot be reached or the download breaks off, the browser takes list and package from the mirrors on GitHub and Codeberg, checked with the same signature.
> - **Reporting problems**: "Seite funktioniert nicht…" saves a report locally, and the feedback menu opens an issue.
> - **Chrome-like user agent**: Fewer warnings about unknown browsers, a smaller fingerprint; can identify as Ladybird on request.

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
> - **Renderer sandbox on Windows:** On Windows, page processes and the image decoder start with a restricted token (no privileges, administrator groups only to deny access) at low integrity, in an AppContainer of their own without capabilities as in Chromium, in a job object without processes of their own, the clipboard or other programs' windows, and with exploit mitigations (forced ASLR, no injected DLLs, no DLLs written by renderers). They can neither change nor read the user's files and registry, neither open the browser or other programs nor reach the network or services of the machine: a renderer reads only the browser's program and resource folders. No renderer starts without this confinement. The video decoder and the media process are confined the same way. The network service, the audio process, the WebRTC process and the compositor run apart from them with their own token without privileges in a job without processes and clipboard. The test `TestWindowsSandbox` checks these process boundaries on a real Windows 11.
> - Automated tests check with every build that a taken-over renderer on Linux can neither read files nor reach the network or other programs, and that random messages from renderers crash no other process; fuzzers for these messages come along.
> - **Namespaces on Linux:** Page processes and the image and video decoders run in user, PID and network namespaces of their own on top of seccomp and Landlock, so they see no other processes and no network; the network process gets user and PID namespaces of its own. On Ubuntu the package brings an AppArmor profile for this.
> - **Checked with BrowserAudit:** The 431 tests of browseraudit.com (same-origin policy, CSP, CORS, cookies, HSTS, sandbox, Referrer-Policy) run as fast as in Firefox; what still differs there are outdated test expectations that Firefox misses the same way, and the CSP `report-to`, which Dumango does not send on purpose, like Brave.
> - **Clear-Site-Data:** Websites can have the browser delete their cookies, storage and cache with the `Clear-Site-Data` header, for example on sign-out, over HTTPS only.
> - **Continuous fuzzing:** Every night 24 fuzzers run with AddressSanitizer over JavaScript including the optimizing JIT, the HTML parser, WebAssembly, CSS, XML, images, fonts, video containers, profile files and the messages page, worker and settings processes send the browser.
> - **Shadow stacks on Linux and Windows:** On processors with shadow stacks (Intel CET, AMD Zen 3 and later) the browser and all helper processes run with a second copy of every return address that ordinary code cannot write. A memory bug that overwrites a return address then ends the process instead of taking it over. All bundled libraries are built with control-flow protection and marked for it, and the WebAssembly JIT keeps the shadow stack in step on exceptions and traps. On Windows all programs and bundled libraries are built with `/CETCOMPAT`, so Windows turns on Hardware-enforced Stack Protection for the browser and its helper processes and enforces it inside the libraries too. The security gate refuses any release in which a file lacks the marking.
> - **Security tests before every release:** A release only comes out once the tests of the sandbox, phishing protection, banking window and Clear-Site-Data pass on Linux and Windows, with fresh profiles, outdated lists and without an answer from the online check.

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

## Build from source

If you only want to use the browser, take the ready-made packages under [Install](#install). For developers:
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

The published RPM packages are also built with link-time and profile-guided optimization: first an instrumented build
(`-DLADYBIRD_PGO=GENERATE -DLADYBIRD_ALLOW_SANDBOX_DISABLE=ON`), then
`Meta/pgo-train.py --build-dir <instrumented build> --profile-dir <profile folder>` records with Speedometer,
JetStream and MotionMark where the time goes, and the actual build uses that profile
(`-DLADYBIRD_PGO=USE -DLADYBIRD_PGO_DIR=<profile folder> -DLADYBIRD_ENABLE_LTO=ON`). The profile covers the Rust code as
well; to merge it, `pgo-train.py` needs an `llvm-profdata` of the LLVM version of rustc (`rustup component add
llvm-tools` or `--llvm-profdata`). Everyday builds do not need this.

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
The release installer is built on GitHub Actions ([`.github/workflows/windows-build.yml`](.github/workflows/windows-build.yml)):
first the vcpkg libraries (cached), then the browser and the installer; once SignPath is set up, the project's own
programs, the uninstaller and the installer are signed there.

The installer's "Datenschutz" page lists the connections the browser makes by itself (update check, filter and
protection lists) and lets you switch them off for new profiles; Settings → Privacy and Security → Automatic connections
can change that at any time. The banking window is available on Windows too (menu → "Banking-Fenster öffnen" or its own Start menu entry). The
installer is not signed yet, so Windows shows "Unknown publisher" while installing; the checksum `.sha256` and the
signature `.asc` next to the installer show that it is unchanged.

## Contributing

Bug reports and improvements are welcome:

- **Report bugs:** [Issues on Codeberg](https://codeberg.org/msdong/Dumango_Browser/issues)
- **Security issues:** please privately, as described in the [security policy](SECURITY.md) (coordinated disclosure after 90 days at the latest, contact also in `.well-known/security.txt`)
- **Source code:** [git.dumango.com](https://git.dumango.com/msdong/Dumango_Browser), mirrored to [Codeberg](https://codeberg.org/msdong/Dumango_Browser) and [GitHub](https://github.com/msdong/Dumango-Browser)
- **Contribute code:** Pull requests on Codeberg

Bugs that also affect the original belong to [Ladybird](https://github.com/LadybirdBrowser/ladybird) as well.

## License and origin

Dumango Browser is a fork of **Ladybird** and, like the original, is licensed under the [BSD-2-Clause license](LICENSE). All copyright notices of the Ladybird and SerenityOS developers are preserved. Many thanks to the Ladybird team for the great foundation.

"Ladybird" is a name of the Ladybird Browser Initiative. Dumango Browser is an independent project and is not affiliated with the Ladybird Browser Initiative.
