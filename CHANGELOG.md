# Changelog

All notable changes of Dumango compared to upstream Ladybird are listed here.
Dumango is based on Ladybird at commit `d64468a0f67`.

## 2026.49.21 – 2027-01-02

### Security: XHTML pages get their content security policy
- In pages sent as XML (XHTML), the browser ignored a content security policy that the page sets in a `<meta>` element,
  so that scripts the policy forbids could run. The sandbox of an `<iframe>` in such a page was affected the same way:
  the XML parser gave elements their attributes only after it had put them into the page.

### Security: gaps in content security policies
- `'self'` no longer allows scripts and frames from `blob:` addresses, as in Firefox and as the standard says.
- `require-trusted-types-for 'script'` now also applies to `importScripts()` in workers, to `eval()` in audio worklets
  and to the address of scripts in SVG images.
- A page from a `blob:` address lost its policy when the user went back to it.
- `'self'` in a `<meta>` policy now works in sandboxed frames, where it blocked the scripts of the page itself.

### Security: checksums of import maps are checked, and `Integrity-Policy` is supported
- The browser ignored the `integrity` section of an import map, so a module with another content than the page expects
  still ran. The checksums now count for imports, module scripts and preloads.
- The `Integrity-Policy` header now works. With it, a page refuses scripts and style sheets that come without a
  checksum. Reports of violations are not sent yet.

### Security: responses with and without credentials no longer share a cache entry
- A request that a page makes without cookies could get the stored response to one with cookies. Pages with the
  `credentialless` embedder policy rely on never seeing such content. Both kinds are now kept apart, as in Firefox.

### Security: code of event handler attributes belongs to no script
- An `import()` in an `onclick` attribute took the nonce and the base URL of the script that called the handler. It now
  always resolves against the document and needs a permission of its own in the policy of the page.

### Security: `Cross-Origin-Opener-Policy` also separates the window name
- A page that this policy puts in a window of its own could still read the name the window had before.

### Security: what the browser loads ahead follows the policies of the page
- While a page waits for a script, the browser already loads what comes next. It now waits with everything behind a
  `<meta>` content security policy until that policy counts, and it follows a `<meta name="referrer">` in between. Until
  now, requests went out that the policy forbids, and with a referrer that the page wanted to keep to itself.

### Security: sandboxed documents have no storage of their own
- The `caches` interface and `navigator.locks.query()` now refuse to work in sandboxed documents without
  `allow-same-origin`, as the standard says and as in Firefox.

### Security: sandboxed documents cannot submit forms moved into them
- A form that an event handler moved into a sandboxed frame without `allow-forms` was still submitted.

### Security: cookies with the protected name `__Host-` need a path
- The browser accepted such cookies without `Path=/`. They then applied to a part of the website only, which the name
  rules out. They are now refused, as in other browsers.

### Security: a frame leaves the frames of other websites alone
- A frame, such as an advertisement, could take the frame around it or next to it to another address, although that one
  belongs to another website. As in other browsers, it can now only do so if its own website embeds that frame.

### Security: isolated parts of a secure page open no unencrypted connections
- Workers from `data:` addresses, workers of sandboxed frames and pages with a sandbox policy did not count as part of a
  secure page and could load unencrypted content. This is now blocked as in the rest of the page.

### Security: partial answers of other websites
- A page could get an answer of another website that only says "the range does not exist" (status 416) where it asked for
  a whole file. Such answers are now refused like other partial answers.

### Security: the secret of allowed scripts stays hidden
- Text that an attacker placed into a page could take the secret (nonce) of a script behind it by means of an unclosed
  second `<body>` or `<html>` tag, and a style sheet could then read it. It is now hidden there as well.

### Security: preloaded module scripts are checked before they run
- A module script that was already preloaded ran without a check of the content security policy for the script element,
  and without a check of the checksum (`integrity`) that the policy allowed it for. Both are now checked.

### Security: less to learn about files of other websites
- The timing data of a page listed the files that a style sheet of another website loads in turn, and told the size of
  files of other websites that allow only their timing to be read. Both are now hidden, as in other browsers. The sizes
  of files that a page may read are now available without that permission.
- A request that another website refused through CORS still told the page when its connection was made and when the answer
  began. It now tells only when it started and ended, as in other browsers.

### Security: service workers do not answer for isolated frames
- The page of a sandboxed frame without `allow-same-origin` came from the website's service worker. It now comes from the
  network, as in other browsers.

### WebSocket connections report and check the chosen protocol
- `WebSocket.protocol` was always empty. It now says which protocol the server chose. As the standard demands, the
  connection fails if the server chooses a protocol or an extension the page did not ask for, or none although the page
  asked for one. Protocol names with separators such as `,` or `/` are refused.

### Your data: settings survive a crash while they are saved
- Settings, passwords, passkeys, permissions, the reading list and other files of the profile were overwritten in place. A
  crash or a full disk at that moment could leave an empty or cut-off file. The new contents now replace the old ones in
  one step.

### Location: no more missing answers and no more crash
- Linux: a website that asked for the location again right after it stopped watching it could crash the browser. Each
  use of the system's location service now has a connection of its own.
- A website that asks for the location while it, or another website, is already watching it gets the known position at
  once. Before, it got no answer and reported after its own time limit that the location could not be found.
- Linux: when a website starts to watch the location, it no longer first gets the position of an earlier day.
- Windows: the browser no longer stands still, in one test for 22 seconds, while Windows decides whether it may know the
  location. The question now runs in a thread of its own.

### Windows: no crash when the browser ends
- The browser could crash at the very end of closing it when messages from it were still waiting. The next start then
  said that it had ended unexpectedly.

### Location: a place of your own
- Settings, permissions: under "Eigener Standort" you can set the exact place that websites with permission get, as
  coordinates or as a link from Google Maps or OpenStreetMap. Without GPS, the system often only finds the region from
  the internet address, and Google Maps then says that it could not determine your exact location. The place stays on the
  device and is not synced. Linux and Windows.

### Websites: pages open faster
- A page visited before no longer lays everything out twice because of its web fonts. Those that are still fresh in the
  website's own cache are loaded as soon as the style sheet names them, without asking the network, and the first layout
  has them. The first content of Spiegel appears after 198 ms instead of 399 ms, that of the BBC after 216 ms instead of
  245 ms and that of heise after 251 ms instead of 276 ms.
- A page whose content arrives right after an empty first picture is shown at once, instead of up to a quarter of a second
  later. What has arrived is also shown if the connection then stalls; until now it stayed invisible until more data came.
- Long lists in several columns, such as the references of a Wikipedia article, are laid out on all processor cores
  instead of one.
- Noting the time of the first content no longer looks at the same surrounding elements again for every piece of text.

## 2026.49.20 – 2027-01-02

### Security: a page cannot reach memory that was freed
- Scripts of a page could make the browser keep using objects it had already cleared away, which can crash the page's
  process or let an attacker run code in it. The sandbox around that process limits what such code reaches. This is fixed
  for the objects of service workers that no longer have a registration, for the options of passkeys read from JSON, for
  the pending flushes of audio and video codecs, for classes whose field initializers change the object, for the caches of
  service workers, and for forms that change while the browser fills in a password or an address.
- `Cache.addAll()` handed a page that defines `then` for all arrays objects of the browser that are none of JavaScript's.

### Security: newer libraries for drawing, video, fonts and network
- ANGLE, which draws WebGL, and Skia, which draws pages, are those of Chrome 159. FFmpeg is 9.0.3, FreeType 2.15.0 and
  curl 8.24.0. They close security holes that became known since the versions used before.
- With medium or full font hinting set in the system, FreeType 2.15 draws letters a little crisper. With slight hinting,
  the usual setting on Linux, text looks the same as before.

### Security: an embedded frame cannot take the whole page elsewhere unasked
- A frame of another website needs a click or key press in it, or the permission of the page, before it may send the page
  around it to another address, as in other browsers.

### Security: a mouse pointer of a website stays inside the page
- A page could set a large picture as the mouse pointer, which then covered the address bar or the browser's questions. A
  picture larger than 32 pixels is now used only where all of it lies within the page.

### Security: passwords and addresses name their website
- The browser says for which website it fills in a password or an address, and the page's process checks it again. A tab
  that moves on in this very moment gets nothing.

### Frames in local files have storage of their own
- A website embedded in a local file shared its storage with the website opened by itself. It is now kept apart, as it is
  for a website embedded in another one.

### Fields of a class do not repeat what an initializer did once
- If the initializer of a class field gave the first object another prototype, or added or removed a property, later
  objects of the class could get that change too although their initializer did not make it.

### The large list of phishing pages arrives again
- Phishing.Database gave up the address of its list, so the browser depended on a mirror that often refuses. The browser
  now loads the list's files from where the project keeps them today, and the build takes the list it ships from there.

### Smaller hardening
- Favorites of the new tab page that arrive by sync open only `http:` and `https:` addresses.
- AVIF and WebP pictures whose frames differ in size from what the file announces are refused.
- The icon of an extension in the toolbar is read only as PNG or JPEG.
- A rule of an extension that changes a header cannot add another one through a line break in the value.
- IndexedDB refuses keys of more than 64 arrays inside one another, as Firefox does. Before, a page could end its own tab
  with one, and a database that held such a key could not be read again after a restart.

### Websites: pages open faster
- A page of another website no longer waits until a process has started for it. One process always stands ready, as it
  already did for new tabs, and has read the rules for cookie banners by then. A small page is there after about 8 ms
  instead of 53 ms. Private windows keep starting a process of their own. Each process still shows one website only.
- Linux: every process starts faster, as the browser's libraries no longer look up each of their own functions by name.
- On eight large news, reference and developer websites visited again, the first content appears 9 % sooner in total.

### Websites: a tab no longer freezes on a picture that cannot be loaded
- A page that answers a failed picture by setting a picture that fails as well, as Stack Overflow does, could lock up the
  tab for good. The page is now told of the failure the way the HTML standard describes, and a picture that failed before
  is requested anew when the page sets it again. The same holds for pictures in SVG.

## 2026.49.19 – 2027-01-02

### Security: a tab's processes stay apart more strictly
- A page's process could, if an attacker had taken it over, reach files of a local page in the same tab's history, or
  remove the history of a frame of another website. The browser now tells the history entries apart by itself, and
  changes a frame's history only for the page that contains or shows the frame.
- Such a process can no longer answer a dialog of another website in the tab, change the tab's zoom, open tabs that
  claim to show a page's source, load a link into the tab past the checks for navigations, or name another website as the
  one that wants to open an external application.

### Security: links cannot open the browser's own pages in a new tab
- A website cannot open the settings or a page held in a `data:` URL. This now also holds for a middle click, a click with
  Ctrl, and the context menu, where the commands that open such a link are grayed out.

### Security: an imported bookmark runs no script in the bookmarks page
- A file with bookmarks may hold one that is a script instead of an address. Clicked in the bookmarks page, it ran with the
  rights of that page, which can read and change all bookmarks. It is no link there any more.

### Security: packed files cannot fill the memory
- The package of an extension and a sync file are unpacked only up to the size they may have.

### Security: blocked cookies stay hidden from every interface
- A website whose cookies are blocked could still read those stored earlier through the Cookie Store API, and learned of
  changes to them. Both are over.

### Security: a certificate exception covers only its certificate
- After an exception for a self-signed certificate, another certificate for the same address was accepted without proof
  that it had been logged publicly (Certificate Transparency). The exception now lifts this check for its own certificate
  alone.

### Security: exported passwords cannot run as formulas
- Fields that a spreadsheet would read as a formula are defused in every case, including those after a line break, a
  separator or a full-width sign. As before, such a field gets an apostrophe in front, which other password managers import
  as part of it.

### Importing files has a size limit
- Files with passwords, bookmarks or an export of another browser are read up to 64 MiB. A larger file brought the
  settings page to a halt.

### A page cannot replace the text that a middle click pastes
- On Linux, a page that selected text by itself put it where a middle click pastes from, such as into a terminal. Only
  what the user selects gets there now.

## 2026.49.18 – 2027-01-02

### Reloading a page with a service worker shows its current content
- A page whose server forbids reusing a stored copy could still show the old one after a reload or a repeat visit when
  its service worker answered from a cache it had filled earlier in the same session. The mark that such an answer comes
  from a cache got lost when the answer was copied, so the browser did not ask the network as intended.

### A service worker knows its scope from the first run
- While a service worker ran for the first time, `self.registration.scope` gave it the address of its script instead of
  the scope it was registered for.

### Reading the console output of pages from a terminal works again
- `DUMANGO_LOG_PAGE_CONSOLE=1`, which writes what pages log to the standard error, was not passed on to the processes
  that run the pages. It had no effect there. The setting remains off unless asked for.

### Tests that failed on every run pass again
- Ten test programs were repaired. Besides the three bugs above, they expected behavior that has changed on purpose since
  they were written. Three more failed now and then on a busy computer for reasons of their own, and no longer do.

### Three engine tests check again
- The test of worker threads waited forever for a lock, as the browser process hands them out since 2026.48.219. The
  test now grants it itself. Two tests of the JavaScript engine compared with code from before it got faster and are up
  to date again. The browser itself was not affected.

### Recording a profile for optimized builds loses nothing any more
- The browser ended its helper processes before they had written what they recorded, so most of the profile of a page's
  process was missing. In builds that record a profile, they now end on their own.
- A build with a new profile now compiles everything anew. Before, it went on using what was compiled with the old one.

### Windows: no helper process stays behind when the browser is killed
- If the browser crashed or was ended in the task manager, one of its helper processes could in rare cases keep running.
  It kept the files of the browser in use, so the next update gave up. Windows now ends all helper processes together with
  the browser, however it ends, as Linux already did. Each of them is under this rule, and under the restrictions of its
  sandbox, from the moment it is created.

## 2026.49.17 – 2026-12-29

### The browser no longer closes while one page replaces another
- When a page from another site replaces the one on display, the window keeps showing the old picture until the new page
  has drawn its first one. For a moment, the window could be asked to draw while that picture was already set aside. The
  whole browser then crashed. This was rare and most likely on a busy computer.

### No rare crash while the browser shuts down
- Work in the background could hand its result to a part of the browser that had just ended, and wrote into memory that
  was already freed. Such late results are now dropped safely. The same protection holds for every helper process.

### Ten tabs need about 300 MB less memory
- Measured with ten news, shopping and reference pages, both versions and Firefox side by side three times: on average
  2374 MB before, 2044 MB after and 1992 MB with Firefox, at the same speed (Speedometer 3.1).
- When a page freed memory, most of it stayed with its process as long as something small next to it was still in use:
  the allocator (mimalloc) keeps its list of free blocks inside those blocks, so not even a system page with nothing
  but free blocks could go back. It now takes such blocks out of the list and returns their pages, in every process and
  not only for hidden tabs.
- The protections of the allocator stay on: blocks are still handed out in random order, and freeing one of the
  returned blocks a second time is detected.
- A page that is in use keeps the memory it is about to need again: the thorough release waits until the page has not
  collected garbage for 20 seconds.

### A test of the network process no longer hangs
- A test helper dropped messages that arrived together with the one it waited for, so the tests for broken HTTP/2
  connections could wait forever on a busy computer. The browser itself was not affected.

### Two threads no longer share a counter when a service worker does not answer
- When a service worker ended without answering a request of its page, its thread changed a counter that belongs to the
  thread of the page. Now it holds nothing of the page, only a number by which the page finds the request again.

### A tab no longer crashes when a worker ends while it loads a local file
- When a worker ended while a file that does not come over the network was still being handed to it, such as a font of a
  local page, the process of the tab crashed. Such a load is now stopped along with the worker, as network requests
  already were.
- Should anything else ever refer to an object of a worker as its memory is taken down, the log now names the object and
  where the reference was made.

### Less work until a page appears
- On a repeated visit, the first content of bbc.com appears about 11 % sooner (median 455 → 406 ms, sooner in all 15
  pairs of visits) and the page finishes loading 4 % sooner. Spiegel and Wikipedia stay about the same.
- The layout of the page before is taken down after the new one has loaded, also when the page is kept for the back
  button, and tidying up memory waits for the new page as well.
- Leaving a page no longer looks through all of its elements for frames, several times over.
- A script that inserts style rules one by one no longer has all rules of the style sheet looked at again for each one.
  That now also holds for rules inside `@media` and `@supports`.
- The content blocker remembers which class names and ids none of its rules mentions, instead of looking them up again on
  every page.

### Element hiding works on pages with malformed names
- A single class name or id with a broken character could keep the content blocker from hiding ads by class or id
  anywhere near it. It now skips just that name.

### Faster engine code through recorded usage
- The Fedora package is optimized with a recorded profile of typical use. So far it covered only the C++ part, and only in
  pieces. Now the profile is complete and also covers the parts written in Rust: the JavaScript engine, regular
  expressions, the HTML parser, styles and layout. Compared with 2026.49.16, Speedometer reaches 18 % more points (11.1
  instead of 9.4) and JetStream about 12 % more (86 instead of 77).

### Faster regular expressions with the `u` and `v` flags
- Patterns with these flags, as tokenizers and other text tools use them, now run in the same fast loop as all others. A
  JavaScript tokenizer (js-tokens in JetStream) takes 11 % less time.

## 2026.49.16 – 2026-12-28

### Pages show up sooner, above all on a second visit
- With everything already in the cache, most of the time until a page appears goes into the page's own process. The
  largest pieces of that work are gone or much smaller:
  - A script that inserts style rules one by one, as many component libraries do, no longer has the order of the style
    layers and all web fonts worked out again for each rule.
  - The search for cookie banners and the matching of long selector lists skip selectors by attribute as well.
  - Content blocker checks look up the exceptions of a page once instead of for every element.
  - An icon taken from a sprite with `<use>` is only rebuilt when the part it shows changes, not with every change of
    the sprite's document.
  - Finding out whether a page has a reader view no longer copies its text.
  - The page before is taken down once the new one is there, and the garbage collector mostly waits until a page has
    loaded, then tidies up right after it.
- On a second visit the first content appeared 25 % earlier on bbc.com, 16 % on spiegel.de and de.wikipedia.org and 11 %
  on stackoverflow.com, with no more memory than before.

### No two-second wait for HTTP/3 servers that do not answer
- Many sites advertise HTTP/3 although a firewall drops its packets. The browser waited two seconds for such a server,
  again every five minutes, before it went back to HTTP/2; www.spiegel.de is one of them. It now tries HTTP/3 on the
  side and uses it only once a connection worked, while pages keep loading over HTTP/2.

### Animations and idle pages take far less processor time
- Where the browser window is painted by the processor (X11 and Wayland without a shared graphics buffer), every frame of
  an animation painted the whole window again. It now paints only the part that changed: a loading spinner went from 11 %
  to 6 % of a processor core and a news ticker from 14 % to 7 %, with the same picture. The window's own share dropped
  from 8–10 % to 2 %.
- On Wayland the desktop is told which part of a page changed, so it does not compose the whole window again either.
- Pages whose scripts ask for every animation frame had all their text and all observed elements looked at 60 times a
  second to find out whether they became visible, even if nothing had moved. This now happens only after something
  changed. On n-tv.de this was more than half of the work of the idle page.

### JavaScript puts fixed texts together ahead of time
- Reading a character of a fixed text (`"abc"[1]`) is now worked out when the script is compiled, and with it every
  concatenation around it. Scripts that hide their texts this way, as many ad scripts do, had put the same alphabet
  together again for each single character. The decoder used on focus.de runs more than 4 times as fast.

### `<marquee>` moves
- Moving text stood still so far. It now follows the HTML standard with `behavior`, `direction`, `loop`, `scrollamount`,
  `scrolldelay`, `truespeed`, `start()` and `stop()`. Where the standard and all browsers differ (what `scroll` and
  `slide` do at the end), it behaves as the browsers do. The compositor process runs the movement, so it stays smooth
  while scripts keep the page busy. It also moves on pages whose security policy forbids inline styles.

### Ten tabs need about 290 MB less memory
- Measured with ten news, shopping and reference pages, both versions side by side three times: 2645 MB before and
  2357 MB after on average, at the same speed (Speedometer 3.1).
- Every tab kept its own copy of the filter lists of the content blocker, about 8 MB each. All tabs now read the same
  one.
- Memory that a page had freed often could not go back to the system, because something small next to it was still in use.
  A process whose tabs are all hidden now gives such memory back as well, on all of its threads. The tab of a long
  Wikipedia article went from 224 to 174 MB.
- The process that decodes videos started as soon as a page only asked which formats can be played, and it stayed as long
  as the page did. It now exits 20 seconds after the last video, and starts again for the next one. A spare one that is
  kept ready goes after one minute instead of five.
- The network processes give freed memory back to the system once they were idle for 5 seconds.

### No tab can alter the filter lists of the others
- The filter lists and the network rules of extensions reached the processes of all tabs in memory that each of them could
  write to. A tab taken over through a security hole could have altered them for all tabs. They are now sealed, so no
  process can change them anymore. On Windows the same now holds for the list of installed fonts.

## 2026.49.15 – 2026-12-28

### No hidden tab keeps a processor core busy anymore
- A hidden tab that keeps a processor core busy is unloaded after a few minutes, but some tabs were left out, and one of
  them could use a whole core for hours:
  - A tab that never finished loading, for example because a server never answers one of its requests. It is now unloaded
    like the others.
  - A tab with unsaved input or one that may show notifications. It stays loaded, but its page and its workers now rest
    between their tasks, so that they use about a tenth of a core. Hidden tabs that share a process are slowed down the
    same way. As soon as such a tab is shown again, it runs at full speed.
- Tabs that play sound, record, download, use the location or belong to a site the user keeps active are never slowed
  down. The log says which tab was slowed down and why it stayed loaded.

### Small animations cost far less where the graphics card cannot share its images
- On some graphics drivers the browser reads every finished frame back from the graphics card. It always read the whole
  window, even if only a news ticker of a few lines moved. It now reads only the part that changed: a page with such a
  ticker went from 13 % to 2 % of a processor core, with the same picture.

## 2026.49.14 – 2026-12-28

### The browser no longer freezes while the disk is busy
- Web storage, caches, cookies, HSTS policies, downloads and the files of websites were saved by the thread that all
  input passes through. While other programs kept the disk busy, a single change could take many seconds to save, and
  the browser took no clicks, did not reload and did not close until then. A thread of its own now saves these changes,
  many at once if they pile up, and pages see each change right away. With every sync of the disk slowed down to two
  seconds, a page that stores data all the time was stopped for 13 of 14 seconds before, and not at all
  now.
- A change that cannot be saved, for example because the disk is full, no longer ends the browser.
- A browser that ends saves everything that is left first, even if that takes a while, and a browser started right after
  it waits for that instead of crashing or starting with old values.

### Pages no longer hang when a server ends a connection early
- heise.de stayed blank with a spinning tab in about 5 of 77 visits with an empty cache. Three causes, all fixed:
  - Servers may allow only few requests at a time on an HTTP/2 connection (heise.de: ten) and say so only once it is
    open. The browser sent up to 17 at once before that, so the server gave up the connection. Now ten go out until the
    server has named its limit, and the others follow on the same connection.
  - When a request was sent again after such a loss while its cookies were still being stored, the late confirmation
    counted as a protocol violation and ended the network process of the site, with everything it was loading.
  - Requests that started just after a network process had ended waited forever. They now fail like those before them,
    so that the page can go on.

### Valid certificates are no longer rejected on a new Windows computer
- Windows only keeps the root certificates that something on the computer needed before, and fetches the others on
  demand. The browser read what was there, so that websites such as easylist.to and with them the lists of the ad blocker
  could fail with "No secure connection". Where a root is missing, the browser now asks Windows, which fetches it. This
  also covers DNS over HTTPS and DNS over TLS. The browser still checks the whole chain itself.
- On all systems, the intermediate certificates the browser ships came before the ones the server sent. One for the same
  authority but another root, as for Google's WE1, could thus lead to a root the system does not have.

### Fields of new objects no longer get lost in compiled code
- Where a function creates an object of a class, but uses it only in a branch that never ran before, compiled code could
  set the fields and private members on one object and hand another one to that branch: `Private field '#x' does not
  exist on object`, or `undefined`. It affected classes with fields that compiled code does not add itself, such as
  those with a class or `eval` in their initial value.

### `x | 0` of a division is a whole number again
- Compiled code could drop the `| 0` after a division in an inlined function, so that `0 / 0 | 0` gave `NaN`.

### `-x` with `x = -0` is found in a `Map` and `Set`
- The interpreter stored the negated -0 and 2147483648 differently from the same numbers written out, so that
  `new Set([0]).has(-x)` was false and `map.set(-x, ...)` added a second entry for 0.

### Regular expressions with nested repetitions no longer take gigabytes
- `(?:(?:a{1000}){1000}){20}` took 3.3 GB and 3 seconds, because each repetition got instructions of its own. Copies now
  have a budget per expression, beyond which a loop counts. The three expressions of a test take 23 MB and 0.04 s
  together.
- The loop that counts, used above 100,000 repetitions before, ran once too often and did not accept required
  repetitions that match nothing: `/^(?:a?){200000}$/` did not match `aa`.

### The fuzzer for compiled code knows more of the language
- The generated programs now have classes with fields and private members, generators, `Map`, `Set`, typed arrays,
  `DataView`, own subclasses of `Array`, regular expressions, closures and labelled loops. They found the three errors in the JavaScript engine above.

## 2026.49.13 – 2026-12-27

### Asking where an element is costs less on large pages
- Each `getBoundingClientRect()` after a change also checked whether the recorded part of the page still covers the
  window, though only the next frame needs to know. The check now waits for that frame. In a recording of a Facebook
  tab, preparing for such questions took 15 percent of the time, a quarter of it for this check. On a test page with
  7,200 rows in 60 scrollers, a change with a question after it takes 0.6 instead of 0.83 ms, and 0.36 instead of
  0.6 ms where only a transform changed.

### Calculating with decimal numbers is faster
- Compiled code took 11 instructions to read a decimal number from a property or array, and more to store one, because
  it first looked for whole numbers. It now handles decimal numbers directly and everything else out of the way. It
  also no longer pads its branches on processors that gain nothing from it, which are all but some Intel generations.
  A simulation of planets takes a third less processor time, and the JetStream tests n-body, navier-stokes and
  raytrace score 39, 16 and 11 percent higher in the js shell.

### Reading and writing binary data is faster
- The methods of `DataView` (`getUint8`, `setUint32`, ...), which decoders and file formats use, ran as full function
  calls. Compiled code now calls short helpers for them and takes about 10 instead of 30 ns per access. `Map.set`,
  `Set.add`, `Set.has`, `WeakMap.get` and `WeakMap.has` take the same way and need 20 to 30 percent less time. The
  JetStream file system tests sync-fs and async-fs score 11 and 5 percent higher in the js shell.

### Arrays of own classes are filled faster
- `new Matrix(n)` of a `class Matrix extends Array` starts without elements, and each first store into it took the slow
  way through the runtime, because only arrays without a class of their own had a fast one. Now every array has it whose
  prototypes hold no numbered properties. Creating and filling such an array of ten elements is about four times as
  fast, and the JetStream machine learning test (ML) scores 28 percent higher in the js shell.

### Searching long texts with regular expressions is much faster
- A search ran the matcher at almost every position of the text, and tried all alternatives there. A pattern that has
  searched a few hundred characters now gets a small table of the characters its matches can have at their first eight
  positions, and skips the positions where they do not fit. The JetStream test regex-dna takes 12 instead of 272 ms per
  run, tagcloud needs 20 percent and the Octane regular expression test 8 percent fewer instructions.

### Generators run faster
- Every value a loop takes from a generator (`function*` with `yield`) went through the setup of a whole function call,
  and looked up where the generator continues in its compiled code each time. A generator that continues in compiled
  code now goes there directly. A loop over a generator takes 38 instead of 62 ns per value, and the JetStream tests
  lazy-collections and js-tokens score 25 and 12 percent higher in the js shell.

### Objects of classes with computed fields are created faster
- A class field whose initial value is not a plain literal (`items = []`, `options = {}`, `color = Color.black`) made
  every `new` leave compiled code: the runtime called a function for the value of each such field. Compiled code now
  adds the fields itself and inlines these functions, for texts and private methods as well. A million objects with
  two such fields take 10 instead of 140 ms, and the JetStream ray tracers with public and private class fields score
  about 50 and 25 percent higher in the js shell. Fields with arrow functions that use `this` still need the runtime,
  but only from there on.

### Functions with a variable number of arguments run faster
- Functions with a rest parameter (`function f(a, ...values)`) could not be inlined, and every call built the array of
  the remaining arguments one by one in the interpreter's code. Compiled code now creates that array itself, inlines
  such functions like all others, and copies the arguments in one go. Reading a rest parameter takes 80 instead of
  220 ms for three million calls, passing it on with `apply` 269 instead of 401 ms, with `g(...values)` 429 instead of
  505 ms.

### Lists of revoked certificates are checked the same way in every build
- The signature of Mozilla's lists covers their entries with sorted names. Sorting was left to a library that keeps
  the order of the server where another part of the build asks it to, and a list would then have been refused. Dumango
  now sorts the names itself.

### Large pages take about a third less memory
- A long test page with 600 posts and 97,000 elements now takes 487 instead of 697 MB, measured with the same page
  before and after. How much a site gains depends on how many elements and pieces of text it has.
- What few elements have, such as offsets of positioned boxes, clip bounds of SVG filters or baselines of atomic inlines,
  is stored beside the elements that have it, no longer with room for it in every element.
- Lines, pieces of text, glyphs and entries of the layout cache take only the room they fill.
- How a short text splits into pieces is no longer kept a second time once its lines are prepared.
- Boxes without images no longer get a second object in the C++ part of the engine.

## 2026.49.12 – 2026-12-27

### The ad blocker no longer slows down large pages such as Facebook
- Rules that only apply to some addresses of a site (`:matches-path(...)`, of which the lists have four for Facebook)
  compared the address anew for every element of the page, and then searched below each element on its own. This ran
  again after every change of the page. In a recording of a Facebook tab each pass took about 220 ms, over and over,
  while comments had to wait. The address now decides once per pass, and one search covers the whole page. In a test
  page with 11,000 elements the longest pause while comments open drops from 90 to 6 ms, the same as without a blocker.
- Where the remaining rules of a page still take long, they now leave the page at least nine tenths of the time.
- Protection against pages that fetch unchanged functions from a new frame searched everything a page had built so far
  with each inserted element, several times over. It now looks once, and only at what enters the document. It also
  covers frames inserted through a `DocumentFragment`, which slipped past it before.
- Answers of a server that hold nothing to remove are passed on as they came instead of being put together again.

### No more outdated DHE key exchange
- Connections up to TLS 1.2 no longer offer the cipher suites with finite field Diffie-Hellman (DHE), as in Firefox,
  Chrome and Safari. The server alone picks the group there, and small or shared groups can be broken (Logjam). This
  holds for websites, WebSockets, TURN over TLS and encrypted DNS, on Linux and Windows. A server that knows nothing
  newer is refused; forward secrecy otherwise comes from the elliptic curve key exchange (ECDHE) as before.

### Packages are signed with one key
- The signature file beside a Fedora package is now made with the same key as the commits and the other packages, not
  with whichever key GPG picks by default.

## 2026.49.11 – 2026-12-27

### Tabs no longer crash in compiled JavaScript on Facebook
- Facebook tabs crashed now and then while scrolling. Where a loop inlines a function that calls a closure, but passes it
  a constant that is no function, the compiler moved reading the closure's environment out of the loop and so ahead of
  the check that the value is such a closure at all. The read then hit memory that is not mapped. What relies on a check
  of a constant now stays behind the check. Ten lines of JavaScript show the crash, which is a test now.

### Less memory and work on pages that ask for their address and for positions all the time
- Scripts that read `location.pathname` or `location.href` in hot code (Facebook does so hundreds of thousands of
  times while scrolling) got a new copy of the address each time. They now get the same string as long as the address
  is unchanged. In a test page with 3 million reads the tab needs 216 instead of 427 MB afterwards, and a read takes
  about 20 % less time.
- Questions for positions (`getBoundingClientRect`, `elementFromPoint`) while scrolling share the table of positions
  that was already worked out for the page, instead of building it anew several times per frame. A test page with 600
  scroll boxes spends about 5 % less script time per frame.

## 2026.49.10 – 2026-12-22

### Settings and tabs respond at once after the start
- After the start the settings, like every other tab, could take many seconds to scroll or to take a click when open
  sites keep large caches (Teams, ChatGPT and others keep hundreds of megabytes). Each page and service worker got the
  whole Cache Storage of its site in one answer, and reading it held up the process that all input passes through.
  Now it gets the names alone and reads the contents in portions on a thread of their own.
- Opening the settings counted right away how much space the browsing data takes up, which read through the storage of
  all sites, a gigabyte or more, while no input was taken (8 seconds in one profile). The counting now runs in the
  background and no longer reads the contents of sites used within the chosen time. The files of the website caches are
  counted in the background too. Deleting all browsing data no longer reads the data first.
- Deleting a cache entry no longer reads the entry first, and asking how much storage a site uses no longer reads
  through the storage of all sites.
- A message that holds up a process for more than 100 ms is noted by name in the local log, so that a stall can be
  traced. Nothing of it leaves the computer.

## 2026.49.9 – 2026-12-20

### Extension buttons in the toolbar
- Pinned extension buttons give way to the address field as in Chrome and Brave: only as many show as fit beside an
  address field of readable width (360 pixels, half the toolbar in a narrow window); the others are reached through
  the puzzle menu, which lists every extension. Widening the window brings them back.
- An extension whose button did not fit shows its button while its popup is open, so the popup hangs from it.

## 2026.49.8 – 2026-12-20

### Extensions from the Chrome Web Store
- Many extensions in the store could not be installed („Eine Signatur der CRX-Datei ist ungültig“): their developer
  key is an RSA key of 1024 bits from years ago, which Dumango refused, while Chrome takes it. Of eight popular
  extensions five are signed like that, among them Google Translate, Adblock Plus, AdBlock and Honey. Such a key now
  counts as in Chrome, but only when the Chrome Web Store signed the same file with its own ECDSA key too; a CRX file
  from elsewhere still needs at least 2048 bits.
- Large extensions failed with „Die Datei ist keine gültige Erweiterung“: Adblock Plus unpacks its filter lists to
  350 MB, above the limit of 256 MB. An extension may now unpack to 1 GB in up to 10,000 files (128 MB per file), and
  one that is still too large says so.

### Downloads page
- about:downloads is calmer and more compact: one row per download with its name, size and site on one line instead of
  a card of three lines with the full path (the path is in the name's tooltip), the time on the right and the actions
  beside it. Each file type has its own small symbol in a soft color (document, table, slides, image, video, audio,
  archive, program, code, font), and a small mark on the symbol shows a running, paused, failed or canceled download.
  Clicking the name of a finished download opens it.
- The downloads are grouped by day („Heute“, „Gestern“, then the weekday and date), with the day's count and a title
  that stays at the top while its rows scroll by. The header keeps title, count, search and „Liste leeren“ on one line;
  / or Ctrl+F jumps to the search.
- Like the downloads pages of Chrome and Brave the page has no pagination: it shows the newest 60 rows and adds the
  next ones while scrolling. Progress of a running download only updates its own row. With 5,000 downloads the page is
  built in under 20 ms.
- The download history is kept like Brave's: finished, failed and canceled downloads stay on the downloads page after a
  restart and after updates, in a table of their own in the profile's database that an older version leaves alone.
  Downloads of private windows and of the banking window are never written to disk. „Aus der Liste entfernen“,
  „Liste leeren“, „Browserdaten löschen“ with the download history (for the chosen time range) and „Beim Beenden löschen“
  remove them from the disk as well. The toolbar's download button and panel show only running downloads and those of
  the last 24 hours, as in Chrome; the downloads page lists the whole history.

## 2026.49.7 – 2026-12-20

### Extensions: filter rules (declarativeNetRequest)
- Extensions can block, allow, redirect and upgrade requests and change request and response headers with
  `chrome.declarativeNetRequest`, as in Chrome: static rulesets from the manifest, dynamic rules that are kept and
  session rules, all rule conditions including domains, resource types, methods, regular expressions and response
  headers, Chrome's order of priority within and across extensions, its limits and its error messages. Filter extensions
  such as uBlock Origin Lite now block ads and trackers, open their „blocked“ page for blocked sites and count blocked
  requests on their button. Rules never apply in private windows or the banking window.
- The rules of all extensions are compiled into one shared table that every page process reads without a copy of its
  own, looked up by the words of the URL as in Chrome's url_pattern_index. The compiled table is kept on disk, so a
  start with uBlock Origin Lite's 21,000 rules is as fast as one without; a redirect to a file of an extension or
  a header change needs host access as in Chrome, and a page can only be sent to an extension's file that the
  extension lets that site open.
- Two compiled tables are kept on disk, because filter extensions set the same session rules on every start: the start
  first uses the rules without them and then those with them. With uBlock Origin Lite this took the browser's process
  two times 120 to 160 ms at every start, which held up the first tab by up to 0.4 s; now it takes 8 and 30 ms.
- uBlock Origin Lite installed under 2026.49.6 would block nothing after the update: the placeholder for filter rules in
  that version reported every call as done and no filter list as on, so it kept "no filter lists" as its choice. On its
  first start with filter rules it now picks its default lists again; its other settings stay.
- Fixed: rules with long domain lists took seconds to read; regular expressions were all refused in the browser process
  after its start, because the stack limit read once at the start could be wrong and was kept.

### Settings › Extensions
- The section is calmer and clearer: the three ways to install are tiles with small symbols in soft colors, and „Aus dem
  Chrome Web Store installieren“ has the store's own link ready, with a button that opens the store. The installed
  extensions show their symbol, version and source in a small label, and removing one asks in the settings' own dialog.

### Settings dialogs
- All dialogs in the settings share one calm look in light and dark mode: the small colored symbol of their section
  beside the title, a quiet close button, soft lines and a slightly tinted footer. They are only as tall as their
  content, so an empty list is one short line with a small symbol instead of a 450 pixel empty box, and a long list
  scrolls inside the dialog. Texts are shorter, the time range of „Browserdaten löschen“ sits beside its label and the
  dialog ends with „Abbrechen“ and a red „Daten entfernen“.
- Removing all exceptions of a permission or resetting all exceptions of dark mode or zoom now asks first, and removing
  the Google Safe Browsing key asks in the settings' own dialog instead of the browser's plain box. A bulk button is
  hidden while its list is empty.
- The close buttons and the buttons in the dialogs' lists (move up, move down, remove) had lost their style to a broken
  rule and showed as framed boxes; they are quiet icons again that fill under the pointer. In „Automatische
  Wiedergabe“ the address field was squeezed to a few letters by the long choice beside it.
- Checked every option of the settings in a test profile: each one is saved, shows the same value after reloading the
  page and after a restart, and dependent options are disabled where they have no effect (the extensions section,
  profiles and sync were left out of the automatic check).

### Fixes
- Microsoft Teams, now at teams.cloud.microsoft, no longer drops to "Sync engine is running in Reduced mode" with
  "REDUCED_CAPABILITIES_TEAMS_AND_CHANNELS". Teams gets its sign-in from login.microsoftonline.com in a hidden frame,
  which only saw the cookies of its partition for cloud.microsoft, as the provider signed the user in silently without
  a click there, so no storage access heuristic applied. As Firefox's redirect heuristic does, a site that sends the
  user straight back to the site they came from, through HTTP redirects or a page that forwards itself within a
  minute, now gets its own cookies in frames of that site for 30 days, but only if the user interacted with it as a
  top-level page within the last 45 days. Those interactions are kept in the profile (a private window's only in
  memory) and are forgotten with a site's data or with recently cleared data. Linux and Windows alike.
- Settings and other tabs could not be scrolled for several seconds after the start when sites keep large caches. Each
  time a service worker opened its site's Cache Storage, the browser stamped the access time on every stored response
  and SQLite wrote the whole cache out again; with 134 MB for ChatGPT and 330 MB for Teams that held up the process all
  input passes through for 1 to 2 seconds per worker, and up to 7 seconds with a cold disk cache. A site's last access
  now takes one small row of its own, so opening such a cache takes about 0.1 seconds and writes nothing large. Clearing
  browsing data of the last hour or day still takes everything a site used in that time. The profile stays readable by
  earlier versions.

## 2026.49.6 – 2026-12-20

### Extensions from the Chrome Web Store
- Settings › Extensions installs extensions from the Chrome Web Store by their link or ID. On an extension's page in the
  store, a bar offers „Zu Dumango hinzufügen“, as the store's own button only works in Chrome. Before anything is
  installed, the settings show what the extension may do.
- A file from the store is only taken if it carries the store's own signature, belongs to the extension asked for and
  matches the size and SHA-256 checksum the store announced; it is downloaded over HTTPS without cookies. An extension
  from the store can only be replaced by a file from the store.
- Extensions from the store are updated automatically, as in Chrome: five minutes after the start and then every five
  hours, the browser asks the store's update service for newer versions, sending only each extension's ID and version.
  An update that asks for more rights or sites waits until the user agrees in the settings. „Jetzt aktualisieren“
  checks at once; Settings › Services › „Erweiterungs-Updates“ turns the checks off, as does the switch for all
  background connections.

### Menu for extension buttons
- A right click on an extension's button in the toolbar, or on its row in the puzzle menu, or its „⋮“ button there,
  opens a menu as in Brave: the extension's page in the store, its options, pinning to and unpinning from the toolbar,
  turning it off, removing it after asking, and the extensions settings. Removing an unpacked extension leaves its
  folder alone.
- An open settings page shows changes made from the toolbar at once.

### Fixes
- `location.ancestorOrigins` is implemented as in the HTML standard. Google's cookie consent page failed with "Ein
  Problem ist aufgetreten" after "Alle ablehnen" or "Alle akzeptieren" without it.
- Quitting no longer crashes when extensions have background pages: their views and the page connections were torn
  down after the parts of the browser they report to on closing.

## 2026.49.5 – 2026-12-19

### Extensions menu, unpacked folders and Chrome IDs
- A puzzle button right of the extension buttons lists every enabled extension. A click opens its popup, or its
  options page if it has no button; the pin shows or hides its button in the toolbar, and the choice is kept.
  „Erweiterungen verwalten“ opens Settings › Extensions. New extensions start pinned, existing ones keep their button.
- Settings › Extensions can load an unpacked folder („Entpackte Erweiterung laden“). The extension runs from that
  folder, „Neu laden“ picks up changes, and removing it leaves the folder alone. Files outside the folder, also through
  links, are never read.
- CRX3 files are verified like in Chrome: every RSA or ECDSA signature must match the archive, and the extension's ID
  is derived from the signing key, so it is the same as in Chrome. A tampered file is refused. A signed extension can
  only be replaced by a file signed with the same key. ZIP files with a `key` in the manifest get the ID from that key;
  extensions installed before keep their ID and data.

### Shorter settings pages
- Rarely changed options wait behind "Weitere Einstellungen", as in Chrome: Certificate Transparency, Google Safe
  Browsing and reported sites under Privacy and security, strict WebRTC protection and the Banking window hint,
  the individual fonts under Fonts, and hidden elements with custom filters under Content blocking. The developer
  options under Advanced are folded away too, and their long explanations show one sentence with the rest behind
  "Mehr erfahren". The settings search still finds everything and opens a folded group while it matches.
- Advanced is about a quarter as long as before (2134 → 503 px), Appearance 1536 → 927 px, Content blocking
  1650 → 1183 px, Privacy and security 2403 → 2056 px. "Nur HTTPS verwenden" is no longer listed twice; its switch
  is under Privacy and security.

### Shorter texts under Privacy and security
- The Quad9 check, the protection lists, Certificate Transparency, Google Safe Browsing and strict WebRTC protection
  each show one short line; the details moved behind "Mehr erfahren". The protection lists have their own row again
  instead of sharing the Quad9 one, and status lines read the same way: "395.743 gefährliche Adressen · Stand …",
  "Aktiv · Log-Liste vom …".

### Font settings like in Brave
- Settings › Appearance has a "Fonts" card as in Brave: the font size of pages (very small 9 px to very large 24 px, or
  9 to 72 px), the standard, serif, sans-serif and fixed-width fonts, chosen from the installed fonts, and the size of
  fixed-width text (13 px by default). Each font shows a preview; "Restore defaults" returns to the defaults above.
- Open pages take a change over at once, without reloading, in every tab and window; new page processes start with it.
  A chosen font that is no longer installed falls back to the default. As in Chrome the standard font is the one of
  text that names no font of its own; it applies while no serif font is chosen. Values are checked when saved (sizes 9
  to 72 px, printable names) and stored in the profile; tests keep the defaults.

## 2026.49.4 – 2026-12-19

### Web pages on Linux use the same fonts as Brave and Chrome
- For `serif` text, which is also the text of pages that name no font, and for `sans-serif` text Dumango took the
  defaults of fontconfig (Noto Serif and Noto Sans on Fedora). Brave and Chrome ask for Times New Roman and Arial, which
  fontconfig resolves to the installed fonts with the same metrics, Liberation Serif and Liberation Sans. Dumango now
  does the same, so pages show the same fonts and line breaks as in Brave and lay out as designed on Windows. Without
  those fonts the fontconfig default stays. Monospace text, the sizes (16 px, monospace 13 px) and Windows, which
  already used Times New Roman, Arial and Consolas, are unchanged; the fonts are the system's, none are bundled.

### Extensions run like in Chrome
- Manifest V3 extensions whose background is a service worker can load further scripts with `importScripts()`. Only
  files of the same extension are allowed; each is checked before anything runs, and errors throw like in Chrome.
  `install` and `activate` fire once the background starts, and `self.clients`, `self.registration` and
  `skipWaiting()` exist.
- Content scripts declared with `"world": "MAIN"` and `chrome.scripting.executeScript({world: "MAIN"})` run in the
  page's own world without extension APIs; all other scripts stay isolated from the page.
- `chrome.notifications` shows real notifications (Linux through the desktop's notification service, Windows as a
  system notification) with `onClicked` and `onClosed`. It needs the `notifications` permission; an extension shows at
  most eight at once, and they end when the extension is turned off or removed.
- `chrome.permissions.request()` asks for optional permissions and sites listed in the manifest, only after a click in
  the extension, in a dialog that names what the extension wants. Granted rights survive updates and can be taken back
  under Settings › Extensions („Zusatzrechte entziehen“); `onAdded` and `onRemoved` fire.
- An extension's popup takes the size of its content (up to 800 × 600 pixels) instead of a fixed size that cut it off.

## 2026.49.3 – 2026-12-19

### Clicking quickly through tabs that have not loaded no longer freezes the browser
- The window asked the Hub to set up each page and waited for the answer, while the Hub itself waited for every newly
  started video decoder (about 300 ms each) and network process (up to 1.2 s). Clicking quickly through many pinned tabs
  after a start froze the pointer for seconds and GNOME offered to end the browser. As in Firefox the window no longer
  waits: it names the new page itself and the Hub sets it up in the background.
- A video decoder starts without holding up the Hub, and one stays ready in reserve (retired after five minutes unused),
  so a new page does not wait for its start. Every synchronous request that takes longer than 250 ms is logged.
- Clicks and Ctrl+Tab in quick succession only highlight the tab; a tab that has not loaded loads once the selection
  rests for 120 ms (at once on any other key or click), so only the tab one stops at starts processes. 15 quick
  Ctrl+Tab presses now start one page process instead of 22.
- Pointing at a tab that has not loaded for 0.3 s starts the network process of its site, which the page then uses.
  Only in normal windows, once per tab, and never more than the kept network processes.
- In memory saver "Maximal" pinned tabs load in the background after a start again, as long as memory allows.

### Video sites no longer jump back to the previous page
- `console.table()` built its rows and columns even while no developer tools were attached, reading every property of
  every row: 50 rows of 500 keys took 11 ms, `console.log()` 0 ms. Anti-devtools scripts in video players
  (disable-devtool) time the two against each other, took the difference for open developer tools and called
  `history.back()`, so filmpalast.to returned to the start page seconds after opening a film's details. As in Firefox
  and Chrome, `console.table()` now only builds a table for attached developer tools; otherwise it logs like
  `console.log()` and reads no properties (now 0.1 ms like `console.log()`).

### Developer tools no longer crash pages whose top-level document is in another process
- Inspecting a frame of another site (style sheets, DOM tree, storage, source, zoom and other requests) reached for a
  top-level document the frame's process does not have and crashed the tab. Those requests now answer empty.

### Workers wait instead of failing
- A site could run at most 64 workers; the 65th failed with an error. As in Firefox (`dom.workers.maxPerDomain`) a site
  may now have 512 workers. A page process still runs at most 64 dedicated workers at once; further ones wait until one
  ends, and a waiting worker that is terminated never starts.

### Build
- The headers of the JavaScript embedding ABI were not generated again when only the Rust sources their build script
  reads changed, so C++ compiled against stale headers and failed. The build now depends on those sources too.

### `$removeparam` in the content blocker
- `$removeparam` rules of the uBlock Origin lists and the user's own rules take tracking parameters out of URLs: of
  navigations of pages and frames, and of requests without CORS, by a redirect within the same origin that fetch follows
  like any other. Requests in CORS mode, such as most `fetch()` and XHR calls, keep their parameters, as a made-up
  redirect would fail their CORS check.

## 2026.49.2 – 2026-12-18

### WebRTC no longer reveals local addresses, and can hide the public one
- Server reflexive candidates named the device's local address as their related address (`raddr`), so pages read the
  local IP from them although host candidates already carried mDNS names. Pages without camera or microphone
  permission now get `raddr 0.0.0.0 rport 0` there, in candidates and in offers and answers, as in Chrome and Firefox.
- For those pages WebRTC gathers only on the interface of the default route, like Chrome's default-route-only policy.
  Behind a VPN that is the tunnel, so no socket on another interface can reveal the real address through its
  connectivity checks, and pages learn nothing about other networks such as container bridges. A camera permission now
  counts like a microphone permission, as in other browsers.
- New setting "Strenger WebRTC-IP-Schutz" under Privacy (off by default): peer connections of pages without camera or
  microphone permission then connect through relay (TURN) servers only, so the public address does not show up in
  WebRTC either. Direct connections without a relay then fail; calls with permission are not affected. The public
  address of the connection is visible to every website anyway; the setting matters mainly behind a VPN or proxy.

### Faster iteration of Set
- Map and Set iterators look up their next entry once per step instead of three times; `for (const v of set)` is about
  25 % faster (82 to 61 ms for 3 million steps). Iterating a Map's entries is still dominated by its entry arrays.

## 2026.49.1 – 2026-12-18

### Sign-in with Microsoft, Google and other providers works with partitioned cookies
- Frames of another site get only the cookies of their own partition. Teams, SharePoint and Outlook on the web sign the
  user in at login.microsoftonline.com and afterwards fetch their tokens from it in a hidden frame, which found no
  sign-in there; the page reported "AuthFailed" and Microsoft showed that sign-in was not possible. Now, as Firefox
  does, a site the user interacted with in the tab and that sent them back to the site they came from within ten
  minutes gets its own cookies in frames of that site, for 30 days, as if it had asked with the Storage Access API and
  been allowed. The same holds for a pop-up a page opened and the user interacted with, for the site it first loaded.
- Only real input and automation count as interaction; a site that only redirects stays partitioned. The access holds
  only for the one top-level site, only over HTTPS, and in a private window only until it closes.

## 2026.48.219 – 2026-12-18

### Web Locks are shared by all tabs and workers of a site
- `navigator.locks` kept a separate lock manager in every window and worker, so a lock that one tab held did not keep a
  worker or another tab of the same site from getting it. Notion checks with such a lock in its shared worker whether a
  tab is still open; the worker thought every tab closed at once, failed with a TypeError and the page waited for its
  database forever. Now the browser keeps the lock request queues and held locks of each storage key in the main
  process, as Chrome and Firefox do, for all windows, frames, dedicated and shared workers of the site, across
  processes. `ifAvailable`, `steal`, `AbortSignal` and `query()` work across them too.
- A document that unloads or a worker that ends gives its locks back, so the others can go on; a page that held a lock
  is not kept for back/forward. Private windows, other profiles and other top-level sites (storage partitioning) never
  share locks, and local files are kept apart per process. Two more Web Platform Tests of `query()` pass.

### Memory: CSS images scrolled far away are released as well
- Background, mask and border images that CSS paints are now released like img elements once everything that paints
  them is more than four viewports from what the viewport shows, and decoded again before they come back. Many shops,
  galleries and feeds show their pictures as backgrounds. On a test feed with a background image per post, the
  compositor stayed at 510 to 650 MB over 320 posts instead of growing to 1.4 GB with 2026.48.218, and went down to
  315 MB after a pause. Screenshots while scrolling back and after jumps showed no background left blank.
- An image used by several elements stays decoded while any of them is near the viewport. Images of the root and body
  elements, which paint the whole canvas, and of pseudo-elements stay decoded.

## 2026.48.218 – 2026-12-18

### Memory: images scrolled far away are released, like in Firefox and Chrome
- Endless feeds such as LinkedIn or Facebook kept every image they ever showed decoded, about 1 to 4 MB per post, in
  the page and in the compositor, which shares their pixels. Decoded frames of images more than four viewports away
  from what the viewport shows are now discarded once decoded images take more than their budget (128 MB per page process),
  keeping the encoded data. An image that comes within three viewports is decoded again in the image decoder while
  the page goes on, so it is ready before it comes into view; one that jumps into view, e.g. after the End key, is
  decoded for the very next paint. Printing and page screenshots decode every image first.
- On an endless test feed with a large image per post, the compositor stayed at 550 to 680 MB over 440 posts instead
  of growing to 1.8 GB, and went down to 340 MB after a pause. Screenshots while scrolling back and after jumps showed
  no image left blank.
- When a tab nears its memory limit, the images out of view are released at once as well.

### Memory limit only as an emergency brake
- A tab that reaches the memory limit of 4 GB is now loaded again once by itself, as Chrome and Brave do with tabs
  they unload, instead of showing the page that explains why it was stopped. Only a page that reaches the limit again
  within 30 minutes, which is a runaway page, keeps that page. Before, only tabs that may show notifications were
  loaded again.

### Tests
- The banking window's security test no longer reads the warning page while it is being replaced, which failed it at
  random with fast builds. A new banking profile no longer logs an SQL error at start-up.

## 2026.48.217 – 2026-12-18

### JavaScript: Facebook crashes in compiled code fixed
- Pages such as Facebook could crash the tab with a memory access error in compiled JavaScript (three reports since
  2026.48.207). The optimizing compiler's check elimination treated the cases of a shape switch that cannot match the
  object's known shape as unreachable without removing them, so code after the merge with another path could use a
  value that only that other path computes. The cases now stay reachable for the analysis, as they are in the graph.
  Found by running Facebook with the compiler's IR verifier (`LIBJS_JIT=verify-ir`); a unit test builds the graph and
  fails without the fix. A JavaScript test expected `new Set([2, 2])` to have two elements and is corrected.

### Phishing protection: fallbacks and the banking window without an answer
- The Quad9 reputation check tries `dns.quad9.net`, then `9.9.9.9` and `149.112.112.112`, each for at most three
  seconds, and the whole online check gives up after eight seconds instead of waiting for the network's timeout.
- URLhaus and Phishing.Database lists are fetched from a mirror when their source fails; a new list with less than a
  quarter of the entries of a large list in use is refused as suspiciously small, and the old one stays active.
- The banking window no longer opens an HTTPS page when no online check answered: a warning says the page's safety is
  not clear, with "Erneut prüfen" and, on the user's word, opening it without the check until the browser quits.
  Pages listed as dangerous still never open there.

### Layout: `<col>` widths in automatic table layout, slot changes
- A `<col>` width was taken as the column's minimum width in automatic table layout, so tables with columns such as
  `width: 50vw` pushed flex containers wider than the page (the FRITZ!Box overview's right column ran out of its
  frame). As in Firefox and Chrome it is now a preferred width; fixed table layout is unchanged.
- Signalling a slot change looked through every slot already waiting, which made adding many slotted elements
  quadratic; a flag on the slot now says whether it waits.

## 2026.48.216 – 2026-12-17

### Password manager: saved sign-ins fill in on framework-built and step-by-step login pages
- Picking a saved sign-in from the list filled nothing on sites built with Angular (such as lotto24.de) and similar
  frameworks: they set an empty value with script before the user does anything, which marks the fields as changed,
  and the browser kept away from changed fields. A field now counts as written only with a value in it; a sign-in the
  user picks replaces what is in the fields, as in Firefox and Chrome, while filling in on its own still only fills
  empty fields.
- The list stayed open after a click on an entry, as it is shown as a tool tip and not as a popup, and even when the
  page moved on to another site; it now closes after the choice and when a new page loads.
- Fields inside shadow trees of custom elements (such as Reddit's sign-in), sign-in forms in frames of the same origin
  as the tab, forms that a single-page application draws after the page loaded, and account fields of sign-ins in
  steps (`autocomplete="username"`, such as Google, Microsoft and X) are now found. Frames of another origin still
  get nothing.
- A saved password only goes into fields the user can see, now also when the user picked the sign-in: Google's and
  Amazon's hidden password fields on the first step stay empty. Fields smaller than 24 × 10 pixels or moved out of the
  page count as hidden.
- The page sees the filled-in value as an `InputEvent` with `inputType` `insertReplacementText`, followed by `change`,
  as in Firefox; React, Vue and Angular take it over (tested with React 18, Vue 3 and an Angular form).
- The last step of a sign-in in steps, which asks for the password alone, no longer offers to save a password without
  an account's name when that password is saved for the site already.
- Tested in a scratch profile with dummy sign-ins on lotto24.de, GitHub, Reddit, Google, Microsoft, Amazon and X
  without sending a form, and on local pages for each case, including hidden fields, honeypot fields and a frame of
  another origin, which stay empty.

### Fuzzing: HTML and CSS fuzzers have an event loop
- The HTML parser fuzzer stopped at every `<video>` with a source: media elements defer work to the event loop, which
  the fuzzer never created, so the night's seven HTML findings were all this one abort in the harness, not in the
  browser. The HTML and CSS fuzzers now create one, as the page process does.

## 2026.48.215 – 2026-12-17

### JavaScript: large objects, DOM accessors in inlined functions and spread stay fast
- Objects that got more than 64 named properties turned into dictionaries of their own, so every new instance of a
  constructor with many `this.x = …` assignments or class fields built a new shape step by step, and compiled code
  that saw a new shape each time discarded itself (JetStream gbemu: 859 discards in 8 s). Properties that the source
  code names (`this.x = …`, class fields, `obj.x = …`) now keep sharing shapes by transitions up to 512 properties on
  objects with an own prototype; computed keys (`obj[key] = …`), deletions and attribute changes beyond 64 properties
  still go to a dictionary, so objects used as maps do not grow transition trees. Copying the descriptor array of a
  shape is linear instead of quadratic. In the js shell gbemu takes 36 instead of 135 ms per iteration and threejs 127
  instead of 209 ms; 20,000 instances with 130 properties need 110 instead of 286 MB.
- Native getters and setters of the DOM (`firstChild`, `className`, `textContent`, …) are now called directly from
  compiled code in inlined functions too, without building the frames of the inlined calls, which happens only if the
  accessor throws. Reading `firstChild` in an inlined function takes 5 instead of 68 ns (Firefox 6 ns), setting
  `className` 119 instead of 193 ns.
- Object spread remembers, per source shape, which shape the copy gets and which slots it copies, so `{...o}`,
  `{x, ...o}`, `{...o, ...p}`, spreading class instances and object rest skip the property-by-property path:
  `{x, ...o}` takes 66 instead of 273 ns, `{...instance}` 38 instead of 145 ns, `{...o, a: 1}` 65 instead of 114 ns.
  Getters, setters on the prototype, non-enumerable and symbol keys, indexed keys and proxies keep the specified
  behaviour.
- Calls with spread arguments (`f(...a)`, `new C(...a)`) from compiled code fill the argument list straight from the
  array: about 15 % less time per call.
- Speedometer 3.1 needs about 0.7 % fewer instructions on the main thread of the page process; most remaining setter
  time is the DOM work itself (`innerHTML`). test262 (53,131 passed, no new failures), all LibJS tests, the JIT IR
  tests and the JIT stress matrix pass; new tests cover large objects, spread and accessors in inlined functions.

## 2026.48.214 – 2026-12-16

### WebRTC: the local description holds the gathered candidates
- Found while checking Microsoft Teams and the other Microsoft web services: once ICE gathering was complete,
  `localDescription` still held no `a=candidate` lines. Web apps that send their offer or answer only after
  gathering (without trickle ICE) handed the other side a description it could not connect to. As the WebRTC
  specification says, each gathered candidate now goes into the pending and current local description, in the
  media section it belongs to, and the end of gathering adds `a=end-of-candidates`. Candidates keep their mDNS
  names, so the description still shows no local addresses.
- Candidates in `icecandidate` events carried an empty `sdpMid`, so the other side of a call could not tell which
  media section they belong to. They now name it (`"0"` with BUNDLE), like in Chrome and Firefox.
- `RTCIceCandidate` now reads its candidate line, as the specification asks: `foundation`, `component`, `priority`,
  `address`, `protocol`, `port`, `type`, `tcpType`, `relatedAddress` and `relatedPort` were always null, so pages
  could not tell a relayed candidate from a host one. A malformed line leaves them null, and the constructor throws
  a TypeError when neither `sdpMid` nor `sdpMLineIndex` is given. WPT `RTCIceCandidate-constructor`: 62 of 65 instead
  of 10, `RTCPeerConnection-candidate-in-sdp` passes.
- The Microsoft sign-in pages, Outlook, Teams, Microsoft 365 and OneDrive load and redirect without errors; signing
  in with a security key goes to the PIN dialog of the YubiKey.

### Connections survive a change of page, without stalling other tabs
- Every navigation to a page in a new tab process came with a new client of the network process, and each client had
  a curl multi, and with it a connection pool, of its own. Going back to a site, or opening it again, waited for a new
  TCP and TLS handshake to a server the browser had talked to a second earlier. The network process now keeps one curl
  multi per top-level site (and whether a cross-site frame asks), which all its clients use for that site's requests,
  so connections, TLS sessions and DNS answers carry over. Pools of different sites never mix, private windows never
  share one with normal windows, and a pool nobody used for two minutes closes. On seven sites visited again the
  answer started after 37 to 54 ms instead of 110 to 135 ms (median); Hacker News loaded in 550 ms instead of 1 000 ms.
- The first attempt in version 213 shared only the connection cache between the clients' multis and was withdrawn: curl
  wakes a transfer that waits for a connection (the limit per server, or a new HTTP/2 connection it could share) only
  from events of its own multi, so a connection freed in another tab's multi left it waiting until it timed out. With
  one multi per site, curl sees every connection of the pool. The earlier attempt also let private windows share
  connections and TLS sessions with normal windows, which could link the two.
- Each tab process may still open six connections to a server, as before: the limit of a site's pool grows by six with
  every tab process using it, so a few tabs holding long-lived HTTP/1.1 responses such as EventSource do not stall the
  rest of the site.
- A pool keeps up to 32 idle connections; curl used to close every idle connection beyond twice the running transfers
  once it was a second old.
- Tested with 16 tabs loading two servers (HTTP/2 and HTTP/1.1) at once, with aborted requests and connections that
  break off mid-response: no request is left hanging. Right after browsing seven sites the network processes hold 2 to
  12 MB more for the open connections; once the pools close, the browser's network process is back below its earlier
  size (19.6 MB instead of 23.1 MB).

## 2026.48.213 – 2026-12-16

### Fuzzing reaches the JavaScript engine, the JIT and the HTML parser
- A security review of the renderer against this year's Chrome and Firefox fixes (type confusion in the JIT,
  use-after-free in the DOM, layout and parser, sandbox escapes through IPC) found the sandbox, the IPC checks and the
  compiler hardening in place, but a gap in testing: the interpreter and the JIT are written in Rust, and the nightly
  fuzzer could not see their coverage, so it barely explored them (5 inputs a second, 1 400 covered edges). The Rust
  crates of fuzzer builds are now instrumented like the C++ code: the JavaScript fuzzer now sees 17 600 edges instead
  of 936 in the same minute.
- New fuzzer FuzzJsJit runs every input with functions compiled after two calls and random exits from compiled code,
  so that the JIT and its deoptimization are tested, not only the interpreter (24 900 edges, 170 inputs a second).
- New fuzzer FuzzHTMLParser parses markup as a fragment in a context element chosen by the input (body, table, select,
  template, SVG, MathML and more), with and without declarative shadow roots, and serializes the result (about 1 000
  inputs a second, no findings so far).
- No change to the browser itself: speed, memory and the sandbox stay the same.

### Tabs no longer crash as they close
- Two objects of a page held on to other objects with a handle meant for code outside the heap: the answer the browser
  awaited for a redirect check, and the frames whose hover state still had to be updated. When a tab process shut down
  and its heap freed everything at once, such a handle could be dropped after the object it pointed to was already
  gone, and the process stopped on a failed check (seen on chat.mistral.ai and blog.dumango.com since version 202).
  Both are now ordinary references the heap follows, which also no longer keep closed frames alive.

### Crash reports say where memory access failed
- A crash on a memory access now records the address that was touched, and frames in generated code (the JavaScript
  JIT) list their address instead of "unavailable". That tells a null pointer from freed memory and shows which code
  ran, so a crash like the rare one on Facebook can be traced from the report alone.

### Windows build on GitHub Actions runs again
- Chocolatey on GitHub's Windows runners now refuses a download without a checksum, so installing pkg-config failed
  and the Windows build stopped after a minute and a half. The workflow now gives Chocolatey the SHA-256 of the
  pkg-config download, checked against the MD5 that SourceForge publishes for it.

### Reused connections report no connection time
- A request that reuses an open connection reports no lookup or connection time in Resource and Navigation Timing,
  as the specification asks.

### The HTTPS-only page names the real problem
- With "Use HTTPS only", the page said that a site "did not answer" over HTTPS even when it did answer with a
  certificate or encryption that could not be trusted, the case in which someone may be listening in. It now says
  which of the two happened.
- A secure connection that broke off in the handshake, before anything was sent, as overloaded servers sometimes do,
  is tried once more for GET, HEAD and OPTIONS requests before the browser gives up, as in Firefox and Chrome.

## 2026.48.212 – 2026-12-16

### Page console output stays out of the system journal
- Everything pages wrote to their console, such as session ids, addresses and the loops of a page that logs without
  end, went to the browser's standard error and so into the system journal, which keeps it on disk: in 85 minutes of
  normal use, 3376 such lines. Like Firefox and Chrome, which only do this when asked, it now goes there only when the
  browser runs from a terminal or with `DUMANGO_LOG_PAGE_CONSOLE=1`. The developer tools still show it.

### Dates that end with a line break
- `new Date()` and `Date.parse()` failed on a date such as `"Wed Dec 16 05:48:26 2026\n"`, the output of `date` with
  the line break that ends it, which a site sent every minute. A tab, a carriage return or a line break now separates
  the parts of a date like a space, as in Firefox and Chrome.

### Search suggestions from Startpage
- Startpage answered every request for suggestions with 403, as the browser sent them without a User-Agent, so the
  address bar showed none. The requests now carry the User-Agent of the browser's pages.

### Log of unloaded pinned tabs
- The log said a pinned tab went after 900 s hidden, the wait of the other tabs, while it had waited an hour. It now
  gives the wait that applied to the tab.

## 2026.48.211 – 2026-12-16

### A modern downloads panel that scrolls
- The panel behind the downloads button often showed a single download in a squeezed list with a coarse scroll bar,
  because the list took the size Qt suggested for an empty scroll area. The list now takes the height of its rows,
  up to about six of them and never more than the window leaves room for, and scrolls within the panel beyond that,
  with a thin rounded scroll bar, while the title and the link to all downloads stay in place.
- The panel is wider (420 px), with larger file icons, more room in each row, a count of the downloads next to its
  title and softer corners, in light and dark mode. It now lists the last 30 downloads of the session instead of 5.
- The panel's code moved out of the toolbar into a file of its own.

### Push messages that are switched off
- A site the user let notify, such as claude.ai, failed with an error when it subscribed to push messages while they
  were switched off in the settings, because the browser rejected the subscription as a failure of the push service
  without telling the user why. The browser now asks, in the prompt under the site settings button, whether to switch
  push messages on, and the subscription goes ahead once they are. Turning the question away keeps them off and is
  not asked again for that site until the browser restarts.
- A site that may not use push messages, because they stay off or the settings keep the browser from connecting, now
  gets a `NotAllowedError`, as for a denied permission, instead of an `AbortError`, so it can tell the user that
  push messages are not allowed rather than that something broke. Firefox hides the Push API when push is off and
  Brave fails with an `AbortError`.
- The question's code is in a file of its own.

### File names in a legacy encoding
- A server that sends the file name of a download in its legacy encoding instead of UTF-8, such as
  `filename="Bericht\xFC.pdf"`, got an underscore for every such letter ("Bericht_.pdf"). Like Firefox and Chrome,
  Dumango now reads such a name as windows-1252 and saves "Berichtü.pdf".

### Shorter notice for unloaded tabs
- The bar that tells why a tab saved by the memory saver loaded again now goes after 5 seconds instead of 12, with a
  shorter text ("Zum Speichersparen entladen, 120 MB frei.").

### Profile training
- The runs that teach the optimizer how Dumango is used broke off now and then, because the counters of the training
  build made a JetStream page pass the 4 GiB limit of a page's process (a normal build needs at most about 3 GiB
  there). The training build now runs without that limit.

### Tests
- The test of the private file system for websites removed every entry of the shared root first, including the file
  another test held open at the same time, and so failed now and then. It now cleans up only its own folder.

## 2026.48.210 – 2026-12-15

### Service workers in embedded pages of other sites
- A page of another site embedded in a frame could not register a service worker: Dumango refused it with a
  SecurityError, so embedded code playgrounds, editors and widgets that need one stayed broken. Firefox, Chrome and
  Brave allow it in a partition of the embedding site, and Dumango now does the same. The worker controls only the
  frames of its origin within that site, sees none of the storage, caches or cookies the site has as a top-level
  page, and its clients are kept apart from those of the same origin elsewhere. Sites with blocked cookies and the
  banking window still get no service worker.
- A navigation in such a frame now also goes through the worker of that partition, as the UI process looked up the
  registrations of the frame's origin without its partition before.

### WebGL in workers on the first start
- On the very first start with a new profile, the browser launches its graphics process only after it has checked
  the system. A worker that drew with `OffscreenCanvas` and WebGL in that time asked for the graphics process once,
  got none, and stayed without graphics for the rest of its life. It now waits up to 10 seconds for the graphics
  process to come up, as pages already do.

### Shorter notices
- The bar notices of a tab are shorter, for example "Tab war zum Speichersparen entladen." instead of a full
  sentence about the memory saver, and the same for the notices about reloading after a settings change, bank
  pages, look-alike bank addresses and the turned-off sandbox.

## 2026.48.209 – 2026-12-15

### Interactive content in ChatGPT works again
- Widgets, sliders and graphics that ChatGPT creates in its answers stayed missing, only their text fallback
  appeared. ChatGPT runs them in a data: module worker, started from a hidden frame that its server serves with
  `Content-Security-Policy: sandbox allow-scripts`. The worker took over that frame's CSP list, and the sandbox
  directive's worker check refused it because the sandbox lacks `allow-same-origin`. The frame is already sandboxed
  and the worker gets an opaque origin anyway, so Chromium and Gecko start it. A data: or blob: worker now no longer
  applies its creator's sandbox directive a second time; a worker whose own response carries a sandbox directive is
  still refused. The failed starts also made ChatGPT retry its worker over and over with hundreds of
  thousands of timeout errors, which is gone too.

## 2026.48.208 – 2026-12-15

### Shadow stacks on Windows also protect the libraries
- On Windows, a mismatched return address is only stopped inside images linked with /CETCOMPAT. The browser's own
  programs and libraries had it, the 46 bundled third-party libraries (Skia, OpenSSL, FFmpeg, ICU, Qt and others)
  did not. They are now built with it too, so the shadow stacks cover 129 of the 130 images. The exception is
  mimalloc-redirect.dll, which mimalloc ships only prebuilt.
- The security gate now refuses a Windows build in which any program or library lacks /CETCOMPAT.

## 2026.48.207 – 2026-12-15

### Hardware shadow stacks are really on now
- The shadow stacks of 2026.48.204 protected no process of the released Linux builds: the release build still took its
  libraries (OpenSSL, ICU, FFmpeg, HarfBuzz and others) from a tree built before the protection, and glibc turns
  shadow stacks off in every process that loads a single unmarked library. The release is now built against the
  marked libraries, so the browser, the web content and the network processes now run with shadow stacks. Only the
  Compositor stays without them on machines with NVIDIA's own driver, whose libraries are not marked.
- So this cannot happen unnoticed again, the security gate every release has to pass now refuses a Linux build in
  which any object the browser loads lacks the shadow stack property.

### Revoked certificates are recognized like in Firefox (CRLite)
- Until now Dumango only refused a revoked certificate when the server stapled its authority's answer, which most
  servers do not do. Now it checks every public certificate against Mozilla's CRLite filters, which hold every
  revocation of the authorities in the web PKI, the same way Firefox does. Nobody learns which sites you visit: the
  check runs on the device. A revoked certificate such as revoked.yr.test-certs.letsencrypt.org is refused, others
  load as before.
- The browser fetches the filters from Mozilla's Remote Settings: a full filter of about 7 MB every few days and
  deltas of a few hundred kilobytes between. It accepts them only with Mozilla's signature, whose certificate chain
  must lead to Mozilla's pinned root, and each file only with the hash the signed list names; an older list never
  replaces a newer one. It checks for news at most every six hours and respects the setting for background
  connections.
- The network processes query the filters right where they are mapped, so all of them share one copy; each keeps only
  about 100 KB of its own. The reader is new Rust code, checked against Mozilla's own implementation with 8.7 million
  queries on the real filters without a single difference. Filters older than ten days are not relied on, as in
  Firefox; then, as before, only the stapled answer counts. Works the same on Linux and Windows.

### Sites with Let's Encrypt's new certificate chain load again
- Let's Encrypt now issues from its new intermediates YR1/YR2 and YE1/YE2 under Root YR and Root YE, which no root
  store trusts yet and which reach ISRG Root X1 and X2 only through cross-certificates. A server that sends its
  certificate without the cross-certificate, such as incomplete-chain.badssl.com, failed: fetching the missing
  issuer over AIA only finds the self-signed new root. Like Firefox, Dumango now ships the intermediate certificates
  of the CCADB that lead to roots Mozilla trusts (1725 certificates, 2.2 MB) and builds chains from them. They add no
  trust: a chain still has to end at a trusted root, and a certificate that only carries an issuer's name without its
  signature is not used. The file is mapped instead of read, so it costs next to no memory, and
  `Meta/generate-preloaded-intermediates.py` refreshes it from the CCADB before a release. Works the same on Linux and
  Windows.

### Faster layout after a change inside a long list
- A change inside one entry of a long list, such as new text or a new width, laid out the whole list again: the block
  container walked all its children, even though their results were cached. With 3000 entries, changing one entry's
  text and reading its size took 4.6 ms (Firefox 0.09 ms). Like the relayout boundaries of Chrome and Firefox, a block,
  flex or grid box in a block flow is now laid out again on its own, with the size its parent gave it before, and the
  list keeps its layout if the box keeps its size. If the size changes, the next boundary above takes over. Boxes next
  to floats, and boxes whose size an ancestor measures (fit-content, inline-block, floats, flex and grid items, tables,
  columns), are left out. The overflow of the list is only computed again when the overflow of the changed box
  changes. Now a text change takes 0.29 ms with 3000 entries (16 times faster) and 0.11 ms instead of 0.26 ms with 100
  entries. This applies to containers with at least 16 children, below that walking the children costs less;
  Speedometer stays the same.

## 2026.48.206 – 2026-12-15

### Protection against runaway tabs, as in Brave
- A tab may now use at most 4 GiB of memory (a quarter of the memory on machines with less than 16 GB), as Chrome and
  Brave end a renderer whose JavaScript heap passes 4 GiB. Before, the limit was 16 GiB, so a runaway page could make
  the whole system swap: a Facebook tab grew to 4.1 GB within ten minutes. A tab over the limit is ended and shows the
  page that explains it, with a button to load it again. Near the limit the tab is first asked to free memory, and its
  hidden tabs are unloaded. Real pages stay far below: Gmail uses about 1.2 GB after hours.
- A hidden tab that keeps at least half a processor core busy for two minutes, once it was hidden for five minutes,
  is now unloaded like the memory saver would, even with the memory saver off. Chrome throttles such tabs as well.
  Tabs that play sound, are in a call, hold unsaved input or download something stay loaded, and timers of hidden
  tabs are throttled as in Chrome as before. Tabs that may show notifications, such as webmail, and tabs of sites
  the user keeps active are not unloaded for this, so new mail is still announced. Should such a tab reach the memory
  limit, it is loaded again once on its own instead of waiting behind the explaining page.

### Memory: pinned tabs are unloaded too, and idle processes give back what system libraries freed
- Pinned tabs were never unloaded, not even when the system was about to run out of memory, so the memory saver did
  nothing for a session with dozens of pinned tabs (36 pinned tabs, 18.8 GB RAM and 6 GB swap after two hours). Like
  Brave and Chrome, a pinned tab is now unloaded when memory runs short, after the other tabs. The "Maximal" memory
  saver also unloads a pinned tab after it was hidden for one hour. It stays pinned in its place and loads again when
  it is selected. Pinned tabs that play sound, hold input, may show notifications or change their title in the
  background stay loaded as before.
- Qt, Skia and the GPU driver allocate with the C library, which keeps what they free. The Compositor now gives that
  memory back after a minute without drawing, and the window process 30 seconds after the user switched to another
  program (glibc `malloc_trim`, `_heapmin` on Windows). After a long session the Compositor holds 36 MB less, the
  window process about 15 MB less, and those pages are no longer swapped out instead of returned.
- Measured over 75 minutes with 9 tabs, a playing video, 40 minutes of opening, closing and navigating tabs on news,
  shop and service-worker sites, then 20 minutes with all tabs closed: no growth while idle, no growth per reload of the
  same page (25 reloads each of four sites), and 278 MB for the whole browser after closing all tabs (Firefox 776 MB).

### Faster JavaScript: objects of classes with computed field values are created faster
- A class field whose initial value is computed, such as `color = Color.#default` or `items = []`, runs as a small
  function for each new object. That function got an environment object of its own on every call, only to hold
  `this`, although its frame already holds it. It now needs one only when an arrow function or a direct `eval` inside
  reads `this`, `super` or `new.target` through it, as for other methods. Creating such objects is about a third
  faster; JetStream "raytrace-private-class-fields" runs 13 % and "raytrace-public-class-fields" 16 % faster.

### Security: fixes for two findings of the nightly fuzzing
- A GIF of 169 bytes whose first frame claims a rectangle far outside the logical screen made a page process allocate
  about 4 GB: like other browsers, such a frame widens the image, which needed a canvas of 22616 × 22616 pixels, and a
  second one for frames that restore the previous picture. A widened image of more than 8192 × 8192 pixels now keeps
  its logical screen, and frames are clipped to it. Ordinary GIFs whose first frame is a little larger than the screen
  still widen it.
- A style sheet of a few kilobytes with deeply nested rules, each with several selectors, made the page hang: each `&`
  stands for all selectors of the rule it is nested in, so the work grew exponentially with the depth of nesting.
  Noting what each selector names now looks at each selector once, and a rule whose selectors would name more than
  262144 simple selectors once every `&` is written out matches no element, like the limits other engines and CSS
  tools put on nesting expansion. Real style sheets stay far below it; a test with 40 nested levels now takes 2
  seconds instead of hanging.

## 2026.48.205 – 2026-12-13

### Faster JavaScript: small helper functions are inlined
- The JIT now inlines callees of up to 40 instead of 30 bytecode instructions. Helpers such as the neighbour-pixel
  function of MotionMark "Images", which call other small functions, now run inside the loop that calls them: that loop
  takes 44 instead of 64 ms per 300 canvases, faster than Firefox (47 ms); the whole test scores 279 instead of 252.
  Speedometer and JetStream stay the same or get slightly faster.
- Loops that read typed arrays at negative indices now and then, like that loop on opaque pixels, keep the fast element
  accesses of typed arrays: the interpreter records such keys as out of bounds instead of as unknown keys, which made
  the JIT add a path for strings. The loop takes 35 instead of 39 ms in the shell.
- Copy loops between typed arrays, like the pixel loop of MotionMark "Images" on real image data, take 4.6 instead of
  6.2 ms per frame (Firefox 4.2). The JIT reads negative keys as undefined and stores undefined and int32 values into
  typed arrays without leaving the fast path, and exits at the rare cases left instead of calling into the
  interpreter, whose effects made it load everything again. A typed array that a getter returns, like
  `imageData.data`, has its length, data pointer and getter checked once per iteration instead of at every access,
  also across stores to other objects. Other typed-array benchmarks (gaussian-blur, navier-stokes, crypto,
  stanford-crypto-aes) stay the same.

### Faster canvas: putImageData() converts whole blocks with vector code
- putImageData() premultiplies the rows of an ImageData, which follow each other without gaps, in one pass of the
  vector code. Before, it converted each row on its own, and the last pixels of each row, too few to fill a vector,
  one by one with divisions: that took a sixth of the time of each put. The pixels and what getImageData() reads back
  stay the same; all 605 canvas tests pass.

### Updates fall back to the GitHub and Codeberg mirrors
- When git.dumango.com does not answer, answers with an error or stops sending, the browser now fetches the signed
  update feed from the GitHub mirror (raw.githubusercontent.com) before the two Codeberg addresses, and the package of
  the update from the GitHub release, then from the Codeberg release, with the same file name and tag.
- The signature with the release key, the expiry and the serial that may not go back are checked for every feed
  exactly as before; a package from a mirror only counts if its size and SHA-256 match the signed feed. GitHub's
  redirect to its file host is followed over HTTPS only.
- A download that receives nothing for 30 seconds counts as stalled (until now it waited without a limit), and a
  download that breaks off, is too large or arrives damaged moves on to the next mirror. Each mirror starts from the
  first byte in a fresh temporary file, so a package is never pieced together from two servers; only a fully checked
  package is handed to the installer (RPM, DEB and the Windows installer alike).
- The download code moved from `UpdateCheck.cpp` into its own file `UpdateDownload.cpp`.
- GitHub stores a file name with a "~", like that of the Ubuntu package, with a "." in its place; the fallback asks
  GitHub for that name, so the DEB update no longer gets a 404 there.

### Windows installer built on GitHub Actions, prepared for SignPath code signing
- The repository is mirrored to GitHub (github.com/msdong/Dumango-Browser); git.dumango.com stays the main repository
  and the update feed. The new workflow `.github/workflows/windows-build.yml` builds the Windows installer on GitHub's
  Windows runners in jobs that each fit GitHub's six-hour limit: the vcpkg libraries first (kept in the Actions cache),
  then the browser with ccache, then the installer, uploaded as an artifact.
- Once the SignPath Foundation has approved the project, the workflow signs the browser's own programs and the
  uninstaller in one request and the installer in a second one; libraries of other projects are not signed. The
  artifact configurations are in `.signpath/artifact-configurations` and require the product name "Dumango Browser"
  and the release version on every signed file.
- Every program of the browser on Windows now carries a version resource (product name, version, shown in Explorer
  under Properties > Details), and the installer's own version is the release version instead of 0.0.0.0.
- The NSIS script can write the uninstaller on its own (`/DUNINSTALLER_OUT`) and take a signed one
  (`/DSIGNED_UNINSTALLER`); `Meta/package-windows.py` gained `--stage-only`, `--reuse-stage`, `--write-uninstaller`
  and `--signed-uninstaller` for this.
- The Windows runners' Visual Studio needs Clang 22 or newer, so the workflow updates LLVM when the runner has an older
  one. A cut-off vcpkg build is kept under a key of its own, so it never passes for the complete set of libraries.
- GitHub shows a shorter README (`.github/README.md`, about a third shorter, without the long build guide, which stays
  in the full README).
- New code signing policy page (`Documentation/CodeSigningPolicy.md`, English `CodeSigningPolicy.en.md`) with the
  roles, the privacy policy and how signed releases are made, linked from both READMEs.

## 2026.48.204 – 2026-12-13

### Faster canvas: drawImage() keeps the pixels known
- `drawImage()` of an image at its own size at whole pixels, without scaling, clip, shadow, filter or global alpha,
  onto pixels the canvas knows (after `getImageData()`/`putImageData()`, or a blank canvas) is now blended in
  WebContent and sent as pixels. The canvas keeps knowing its pixels, so the next `getImageData()` needs no round trip
  to the Compositor: 5 µs instead of 140 µs for a 50×50 canvas. After four such draws without a read, draws are
  recorded as before, so pages that draw many images and never read back stay as fast as before.
- `getImageData()` on pixels the canvas knows no longer waits for the page's Compositor to start.
- `putImageData()` passes groups of transparent pixels, such as the background of an icon, straight through instead
  of converting them, and the pixels of a put are copied into the command stream without being zeroed first: 300
  puts of 50×50 icons take 3.1 instead of 5.9 ms.
- MotionMark "Images" at 300 canvases: 55 instead of 39 frames per second. A new test compares the blended pixels with
  what the Compositor draws; all canvas and image tests pass.

### Faster typing and less idle work
- A frame the page finishes after a quiet while, as for a key press, is now presented at once instead of at the next
  display tick. Frames that come at about every tick, as for an animation, still keep to the ticks.
- Spelling markers: a page that sets a text field's value on each key press, as chatgpt.com does, dropped every marker
  of the field, and the next check put them back. Each change restyled the field and all its ancestors (about 30
  elements, twice per key, 17 to 35 ms). The elements of a field that has held markers now keep their
  `::spelling-error` styles while the markers come and go; the underlines are unchanged.
- Box shadows of shapes other than rounded rectangles (such as `corner-shape`) were worked out with path operations on
  every frame, which took most of the 9 ms the compositor spent on each chatgpt.com frame. The shapes are now kept
  while they are drawn, and the same Skia path lets Skia keep its blurred mask: about 0.9 ms per frame.
- Scroll-driven animations updated their animations on every rendering update even when the scroll position had not
  moved, and each update asked for the next one, so a page with such animations redrew 60 times a second while idle
  and every key press waited for the next tick. A scroll timeline that stood still now updates only animations with a
  pending task; a view timeline whose subject moved still updates all of them.
- chatgpt.com, from key press to the frame on screen (same test setup): 45 ms before, 21 ms now, Firefox 38 ms. The
  scroll-timeline, view-timeline, animation, highlight, spelling, selection and box-shadow tests pass.

### Tasks with changeable priority: TaskController and TaskSignal
- `TaskController`, `TaskSignal` and `TaskPriorityChangeEvent` from the Prioritized Task Scheduling specification
  (WICG), in pages and workers. A `TaskController` is an `AbortController` whose signal carries a priority;
  `setPriority()` changes it and fires `prioritychange` with the previous priority.
- Tasks of `scheduler.postTask()` that get a `TaskSignal` and no priority of their own follow the signal's priority:
  when it changes, they move to the queue of the new priority and keep their order there, also while they wait for
  their delay.
- `TaskSignal.any()` combines signals for aborting and takes a fixed priority or follows the priority of another
  `TaskSignal`, as the specification describes.
- A `TaskSignal` works everywhere an `AbortSignal` does (event listeners, `fetch`, streams, Web Locks, credentials,
  `AbortSignal.any()`).
- Imported 11 Web Platform Tests for TaskController, TaskSignal and `postTask()` with signals; all of them pass, as do
  a new test of our own and the whole LibWeb test suite.

### Faster canvas: putImageData() at Firefox speed for small blocks
- Each `putImageData()` used to create a shared memory file of its own for the pixels the canvas keeps to read back.
  These pixels now come from reused memory blocks, so a small `putImageData()` costs 0.7 µs instead of 20 µs.
- Blocks of up to 32 KiB travel inside the command stream to the Compositor instead of in shared memory of their own,
  in batches that stay below 48 KiB, so that each batch is one socket message.
- Premultiplying and the exact round trip for reading back run on four pixels at a time with SSE2, or eight with AVX2
  where the processor has it (detected at run time, since release builds only assume x86-64-v2), with one division for
  every group of pixels. Unit tests check that both give exactly what the pixel-by-pixel conversion gives.
- Fingerprinting noise on read-back pixels keeps its positions per seed and canvas size instead of computing a random
  number for every pixel. The noise itself is unchanged; a new unit test compares it with the old computation.
- In the MotionMark "Images" replica with 300 canvases, a frame now needs 19 ms instead of 34 to 48 ms after the
  previous step (Firefox 161 on the same machine: 17 ms). `getImageData()` is faster than in Firefox (3.2 instead of
  4.0 ms for 300 calls). All 603 canvas tests pass; a new test checks that small and large `putImageData()` blocks
  reach the Compositor exactly.

### Faster canvas: pixels read back without asking the Compositor
- `putImageData()` now premultiplies the pixels itself and `getImageData()` unpremultiplies them itself, with exact
  integer rounding, so the canvas knows which pixels it holds. Reading pixels right after putting them, also
  translucent ones, no longer waits for a round trip to the Compositor, and a fresh readback returns the same values.
- A canvas that mostly sets pixels with `putImageData()` is drawn in memory instead of on the GPU, as canvases that
  read back often already were.
- Pages that animate many canvases by reading, changing and putting back their pixels (MotionMark "Images") need about
  half the time per frame: 34 to 48 ms instead of 64 to 93 ms for 300 canvases. All 602 canvas tests pass; a new test
  checks translucent pixels read the same before and after the canvas draws elsewhere.

### Security: continuous fuzzing, first finding fixed
- The 22 fuzzers (JavaScript, regular expressions, WebAssembly, CSS, XML, JSON, URL, cookies, images, fonts, video
  containers, profile files and the messages renderers, workers and settings pages send the browser) now run every
  night with AddressSanitizer against the published state of the code, and keep their corpus between nights.
- First finding: a message from a compromised page or worker process could name four billion attachments in the data
  of a posted message, and the browser process reserved room for all of them, more than 10 GB, before it noticed the
  message had none. The count is now checked against the attachments the message carries; a test covers it.
- The CSS parser fuzzer set up its JavaScript agent in a static constructor, before LibJS's error types existed, and
  crashed on start: it now does so in `LLVMFuzzerInitialize`, which the standalone entry point calls as well.
- Second finding: an `@import` in a style sheet parsed without a document dereferenced the missing document when it
  started its fetch. Such an import now stays empty. The CSS parser fuzzer also skips input that is not valid UTF-8,
  which style sheets never are once decoded, instead of stopping at that entry point's check.

### Security: hardware shadow stacks on Windows
- All programs and libraries of the browser are now built with `/CETCOMPAT`, so on processors with shadow stacks
  Windows runs the browser and every helper process (pages, network, images) with Hardware-enforced Stack Protection.
- With it on, Windows continues a thread after an exception only at an address it trusts, which a memory access trap in
  WebAssembly compiled code was not: the page's process ended where the trap should have thrown. The fault handler now
  continues at a fixed point in the browser's own library, which jumps on to the trap exit.
- WebAssembly (four JIT modes), JavaScript (also under JIT stress) and a page that traps 2000 times in compiled code
  pass on Windows 11 with the protection on in every process.

### Security: hardware shadow stacks on Linux
- On processors with shadow stacks (Intel CET, AMD Zen 3 and later) the browser and all its helper processes now run
  with one: a second copy of every return address that ordinary code cannot write, so a memory-safety bug that
  overwrites a return address crashes the process instead of handing over its control flow.
- glibc switches the shadow stack on only when every library is marked compatible, which none were before. The
  dependencies are now built with `-fcf-protection=full`, the browser's own libraries, whose Rust and generated
  assembly code carry no marking, are marked by the linker, and libvpx comes hardened with the browser instead of from
  the system. The helpers start with it on, and the browser through its desktop launcher; `LADYBIRD_SHADOW_STACK=off`
  leaves it off to rule it out when looking into a crash.
- The WebAssembly JIT skipped frames on exceptions, traps and tail calls without telling the shadow stack, which would
  have crashed: it now pops the entries of the frames it skips.
- JavaScript (three JIT stress modes), WebAssembly (six JIT modes) and all 20633 LibWeb tests pass with the shadow
  stack on. It costs 2.6 % in Speedometer 3.1 and 3.7 % in JetStream 3, with the same memory.

### Cookie banner detection 15 times faster
- Looking for cookie banners matched all 220 detector selectors against every element of a page, up to eight times
  per document, which took 3.6 % of the Speedometer run. A query with a long selector list now sorts its selectors by
  the id, class or tag name their subject requires and tries on an element only those it can match, and leaves out for
  the whole walk the selectors naming a class or attribute the document lacks. The detector query runs about 15 times
  faster; `querySelector()`, `matches()` and `closest()` with long selector lists benefit the same way.
- Results are unchanged, which new tests compare against the single selectors in standards and quirks mode.

### Memory: the garbage collector no longer lets the heap balloon
- The collector picks how much may be allocated before the next collection from what a collection costs. It counted
  the time to sweep the dead cells too, which grows with that very budget, so a script that allocated quickly drove
  the budget up to its 256 MB ceiling while keeping only a few MB alive. Now only marking and sweeping the live cells,
  which every collection repeats, decide the budget; the dead cells cost the same however often the heap is collected.
- JavaScript that allocates many short-lived objects needs 40 to 80 % less memory (raytrace 576 to 107 MB,
  earley-boyer 350 to 138 MB) and spends half as long in the kernel on fresh pages; raytrace runs 9 % faster, the
  others as fast as before.

### DOM: creating elements and setting attributes costs less
- Building lists of elements with `innerHTML`, `createElement()`, `className` and `setAttribute()`, as the
  Speedometer to-do apps do, runs about 6 % fewer instructions:
  - insertion and `contenteditable` changes register GC roots only when they need them;
  - names of elements and attributes and the wrapper classes of the JavaScript engine are found in small caches
    before the global tables;
  - the classes of a `class` value that many elements share are split once and reused;
  - keywords such as the `type` of an `input` are compared without decoding UTF-8;
  - lowercase attribute names are looked up without making a lowercase copy first.
  - every DOM change marks the highlight pseudo-elements (`::selection`, `::search-text`, `::spelling-error`,
    `::highlight()`) for a style update in one step instead of four;
  - inserting an element rules out a `nonce` attribute from its name filter before reading its attributes.
- Behaviour is unchanged; the full LibWeb test suite passes.

## 2026.48.203 – 2026-12-12

### Windows build without libvpx
- The media server built only where libvpx is present: its VP8 and VP9 helpers are now left out where the encoder is,
  so the Windows build, which has no libvpx, compiles again.

### Memory: long scripts no longer pile up detached lists and media
- A list (`ul`, `ol`, `menu`) that a script fills outside the document was held until the next rendering update, with
  all of its items. A script that builds many such lists without returning to the event loop grew by about 400 MB per
  second; it now stays flat.
- A `video` or `audio` element that `innerHTML` creates was held until the next microtask checkpoint, because moving
  it out of the parsed fragment counted as removing it from the document. Such loops grew by up to 800 MB per second;
  they now stay flat. Removing a media element from the document still pauses it as the standard asks.
- The network process kept the rows of every disk cache entry it had looked up in memory, with all their headers, and
  grew by about 55 KB per visited page over a long session. It now keeps only the recently used ones at hand and reads
  the rest from the cache index again; after 600 page loads it stays at 71 MB instead of growing.
- An `object` element outside the document no longer queues the task that decides what it shows; it gets one once it
  is inserted, and only then may fetch its resource. A `details` element no longer holds its built-in shadow tree, and
  itself, until the end of the script through a slot change signal and a load event task of its internal style sheet
  that no page can observe. Loops building these grew by 150 to 800 MB per second; they now stay flat.

### scheduler.postTask() and scheduler.yield()
- Pages and workers have the Prioritized Task Scheduling API that Chrome and Firefox have: `scheduler.postTask()` runs
  a callback in a task of its own, user-blocking tasks before user-visible ones before background ones, each priority
  in order, after a delay if asked, and takes it out again when its `AbortSignal` aborts. The promise gives what the
  callback returns or throws.
- `scheduler.yield()` lets a long script give way to input and rendering and go on before other user-visible work, as
  frameworks such as React use it. `TaskController` and `TaskSignal`, which change priorities on the way, are not there
  yet.

### Security policy
- The security policy names response times (receipt within 3 working days, a severity within 7) and target times for a
  fixed release by severity, from 7 days for a critical issue to the next release for a minor one, and the supported
  versions: the newest release for Fedora, Ubuntu and Windows.
- Disclosure is coordinated with the usual 90 days instead of 30, shorter for issues that are already exploited. The
  policy describes how the browser guards against issues and has an English summary.
- `.well-known/security.txt` gives the contact and the policy machine-readably, as RFC 9116 describes.

### Faster Array.prototype.sort()
- Without a comparator, numbers and other primitives are turned into their strings once per element rather than twice
  per comparison: sorting 200,000 numbers takes about a fifth of the time (1.6 s to 0.3 s for three runs). Objects and
  symbols still take the steps as written, so a toString of the page runs as before.
- The merge sort sorts short runs by binary insertion, merges through one scratch list instead of new lists on every
  level, and leaves two runs that are in order already as they are. An array that is sorted already, or in strictly
  descending order, takes one comparison per element. The sort stays stable, and a comparator such as `() => 1` still
  leaves the order unchanged, as in other browsers.

### Saving passwords as in Brave
- The offer to save or update a password shows the account's name and the password, hidden behind an eye that shows
  it, and both can be corrected before they are kept. A password is never saved empty.
- With the passwords locked by a master password, a new account is offered at once and the master password is asked
  only when the user saves it. Before, the unlock dialog came first, before the user even knew why.
- "Später" puts the offer behind a key in the address bar, which opens it again until the tab leaves the site, as in
  Brave. An update offers "Nein danke" and "Aktualisieren".
- The strong password the browser suggests is saved by itself when the form is sent with it, and a notice says so,
  with the way to the saved passwords. A site the user never saves passwords for, a private window and a banking
  window without a master password get no suggestion they could not keep.
- A page that signs in with script and no form is now noticed too: when it takes away the password field the user
  typed into and left, the browser offers to save the password, unless the page only redrew the field with the same
  password.

### New look for the banking hint and the password unlock
- The question before a bank's site opens in a normal window shows a green bank symbol and three choices as cards with
  their own quiet symbols: the banking window (recommended for a known bank), a private window, which is new, and going
  on in the tab. "Nicht mehr fragen für diese Seite" is a quiet link beside "Abbrechen". A site that only looks like a
  bank shows the orange warning shield and suggests none of them.
- Unlocking the passwords uses a calm indigo instead of the warning orange, a key at the start of the field, a button
  with an eye that shows what was typed, a clock beside "Entsperrt lassen für" and a proper arrow on its list.
- Both dialogs draw their own title bar with the browser's logo and rounded corners, in the light and the dark theme.
  The symbols of all dialogs have a soft gradient and a faint ring.

### Windows: every helper process starts confined
- On Windows the video decoder and the media server now start like the renderer: with a restricted token at low
  integrity, in an AppContainer without network and in a job that keeps them from starting processes, from the
  clipboard and from other windows. They decode what websites send and need nothing but their IPC connections.
- The audio server, the WebRTC client and the compositor start like the network service: without privileges, with
  administrative groups kept only to deny, at no more than medium integrity, in a job, and with the exploit mitigations
  of the renderer. The compositor's job leaves it the browser's window, which it draws into.
- Each of these helpers checks its confinement before it handles anything, and does not run where a part is missing.
  Before, only the renderer, the image decoder and the network service were confined on Windows. The Windows sandbox
  test covers the new kind of confinement.

### Content blocker on from the start
- A new profile blocks ads and trackers from its first start, as Brave does: the content blocker and the daily
  update of its lists are on, with EasyList, EasyPrivacy, the uBlock Origin lists that complement them (ads, privacy,
  badware, repairs, quick fixes) and the regional list of each preferred language, such as EasyList Germany. Before,
  a new profile came with the content blocker off, and the welcome page only offered to turn it on; its switch is now
  on, and turning it off there turns off the blocker and the list updates.
- A profile that was already saved keeps what it chose. Tests, which run without network, start without the lists.

## 2026.48.202 – 2026-12-11

### Crash reports of sandboxed helpers name the signal
- A sandboxed helper process (ImageDecoder, RequestServer and others) is the first process of its own PID namespace,
  where the kernel does not let a process die of a signal it sends itself. Its crash handler then ends it with exit
  code 128 plus the signal. The crash report now reports that exit as the termination by the signal it caught,
  instead of "Exit code: 139". The crash report tests of all helpers pass again.
- The banking-site test of TestLibWebView finds the shipped list by its path in the source tree instead of a path
  relative to the compiled file, which a build with ccache rewrites.
- Meta/browser-benchmarks.py can run single Speedometer suites (`--speedometer-suites`) with more iterations
  (`--speedometer-iterations`) for profiling, and records for each suite the time of its steps and the time until the
  page has rendered them.

### Faster tokenizers with regular expressions
- `exec()` and `test()` of regular expressions read and write `lastIndex` in its slot where the object still has the
  shape every regular expression literal starts with, instead of a property lookup through a cache. Others take the
  usual way, so a `lastIndex` made read-only or a frozen expression still throws.
- Unicode properties like `\p{ID_Continue}` answer for ASCII characters from a bitmap made when the expression is
  compiled, without asking ICU.
- js-tokens, a lexer built from sticky expressions, runs 16 % faster (81.9 ms to 68.5 ms per iteration). Checked with
  test262 (RegExp, String, Symbol, Annex B), the LibJS tests, the regex unit tests and comparisons with V8, also for
  read-only, frozen and `valueOf` cases of `lastIndex`.

### Faster searches for alternatives of literal strings
- Regular expressions like `/foo|bar|baz/` jump from one occurrence of a first character of an alternative to the next
  (with memchr for up to three distinct characters in Latin-1 strings) instead of trying every alternative at every
  position. Such a search over a 240,000-character string is 1.8 times as fast (222 ms to 124 ms for 500 searches).
  Checked with test262 (RegExp, String, Annex B), the LibJS tests, the regex unit tests and a comparison with V8.

### Faster private class fields
- Compiled code that reads, writes or tests private fields (`this.#x`, `#x in o`) no longer calls into the runtime to
  resolve the private name each time. It checks that the frame's private environment is the one the function had
  when it was compiled, which fixes the symbol, and exits to the interpreter for other closures of the function.
  raytrace with private fields runs 17 % faster (72.6 ms to 60.4 ms per iteration). Checked with test262 (also with
  every function compiled at once for the class tests), the LibJS tests, the JIT test matrix and a new IR test.
- The unit tests of the garbage collector's allocator build again after the change that frees dead cells directly.
- The interpreter assembly snapshot test expects the InitializeInstanceElements handler that the interpreter has had
  since 2026.48.151.

### Faster hash and crypto arithmetic in compiled code
- `(h + 0x9e3779b9) | 0`, `((a >>> 0) + b) | 0` and other sums of int32 and uint32 values with integer constants up
  to 2^32 that end in ToInt32 now compile to wrapping int32 additions instead of double arithmetic with a conversion
  at the end. A hash loop of this kind runs 4.4 times as fast (135 ms to 31 ms, V8 19 ms). Checked with test262, the
  LibJS tests, the JIT test matrix and the IR tests, with a new IR test.

### Faster `Map` and `Set` lookups
- Collections with more than eight entries compare keys other than strings and BigInts by their bits when they look
  them up, and compare strings by identity before their contents. `map.get()` with number keys takes 14 % less time,
  with string keys 15 % less. Checked with the test262 Map, Set, WeakMap and WeakSet suites and the LibJS tests.

### Faster calls of closures: inlined behind a closure check
- A call site that calls many closures of one function (a table of handlers made by one function expression, event
  callbacks created in a loop, functions returned by a factory) now inlines that function in compiled code and only
  checks that the callee is one of its closures, instead of building a frame for every call. Such calls run about
  4.4 times as fast (20 million calls: 132 ms to 30 ms, V8 22 ms). Sites that call different functions keep the
  generic call. Checked with test262, the LibJS tests, the JIT test matrix (eager, warm and exit stress modes) and
  the JIT IR tests, with a new IR test for the inlined call.
- The inlined function reads its environment from the checked closure, so that nothing reads it before the check: a
  site in a loop whose callee was sometimes `undefined` crashed the tab in the full JetStream run (Basic, after 63
  other benchmarks). Checked with a full JetStream run in the browser.

### Faster `indexOf()` on arrays of objects
- `Array.prototype.indexOf()` on packed arrays compare objects, symbols, booleans,
  `undefined` and `null` by identity in one step instead of the full strict-equality check per element. JetStream
  ai-astar, which searches its open and closed lists this way, takes 38 % less time (27.1 ms to 16.7 ms per
  iteration in the js shell). Checked with the test262 Array and TypedArray suites and the LibJS tests.

### Faster garbage collection: dead cells freed without a call per cell
- The sweep that follows a collection now frees dead cells itself: it runs the destructor, if the type has one, and
  marks the cell dead, instead of calling into the C++ allocator for every cell. The check that a cell is freed only
  once stays. JetStream splay, which keeps the collector busiest, takes about 3 % less time in the js shell; builds
  with AddressSanitizer keep the old path, which poisons each dead cell.
- Measured before the engine work (2026.48.201, one run each, fresh profiles): Speedometer 3.1 Dumango 8.85, Firefox
  20.48, Brave 26.67; JetStream 3.0 Dumango 66.6, Firefox 157.0, Brave 179.7. In the js shell, splay is already
  faster than V8; the gap lies in compiled code (delta-blue, ai-astar, Basic and gbemu take 4.5 to 5 times as long
  as in V8), which the next steps address.
- Checked with test262 (52,897 passed, as before), the LibJS tests, the GC unit tests and the full LibWeb test suite
  (20,629 passed).

## 2026.48.201 – 2026-12-11

### Web platform: WebCodecs VideoEncoder and AudioEncoder
- New `VideoEncoder` and `AudioEncoder` (windows and dedicated workers): scripts encode `VideoFrame`s to VP8 and VP9
  (profile 0) and `AudioData` to Opus, with `configure()`, `encode()` (including forced key frames), `flush()`,
  `reset()`, `close()`, `encodeQueueSize` with `dequeue` events, `isConfigSupported()` and the error cases of the
  standard. The first output after each `configure()` carries the `decoderConfig` that a `VideoDecoder` or
  `AudioDecoder` needs, with the OpusHead as its description. Bitrate, constant or variable bitrate, frame rate,
  realtime latency and the Opus options (frame duration, complexity, packet loss, FEC, DTX, signal and application)
  are honored; frames are scaled to the configured size and audio is resampled to the 48 kHz Opus works with.
- Encoding runs in the sandboxed media server, never in the page's process; each process may hold at most 64
  encoders and the server checks every size and count it is handed.
- `AudioDecoder` now hands out interleaved `f32` audio as other browsers do (was `f32-planar`); `copyTo()` converts
  to every format as before.
- WebCodecs WPT: `video-encoder` 12 of 12 in windows and in workers, `video-encoder-config` 41 of 41,
  `audio-encoder` 28 of 28 and `audio-encoder-config` 51 of 51. New test that encodes VP8, VP9 and Opus and decodes
  them again with the colors and samples kept. `transfering` now passes 14 of 14 and `videoFrame-createImageBitmap`
  1 of 1, which both encode first. The full LibWeb test suite (20,629 tests) and the Rust workspace tests pass.

### Fixed: JPEG photos are shown the right way up
- JPEG images now follow the orientation in their Exif data, as PNG images already did and as CSS
  `image-orientation: from-image` asks by default: photos from phones and cameras that were stored sideways or upside
  down are shown, laid out, drawn onto canvases and decoded by `createImageBitmap()` and `ImageDecoder` turned the right
  way. Broken Exif data only loses the orientation, never the image.
- The sandboxed ImageDecoder process reports the orientation it applied, so `createImageBitmap(image, {
  imageOrientation: "none" })` gives the pixels as stored in the file, as in other browsers.
- WebCodecs WPT: `image-decoder` 32 of 47 (was 18) and `image-decoder-image-orientation-none` 16 of 16 (was 2);
  `createImageBitmap-exif-orientation_none` keeps passing 8 of 8. New test for an `<img>`, `drawImage()` and
  `createImageBitmap()` of a turned photo; the full LibWeb test suite (20,622 tests) passes.

### Fixed: PNG export of translucent canvas pixels
- `toDataURL()`, `toBlob()` and `convertToBlob()` wrote the premultiplied colors of a canvas into PNG files, so every
  translucent pixel came out too dark (half-transparent blue was stored as dark blue). PNG files now hold the
  unpremultiplied colors, as in other browsers, and a bitmap without alpha is written as an opaque RGB image. New
  canvas test and LibGfx tests; the full LibWeb test suite (20,621 tests) passes.

### Web platform: WebCodecs ImageDecoder
- New `ImageDecoder`, `ImageTrackList` and `ImageTrack` (window and dedicated workers): scripts decode PNG, APNG,
  JPEG, GIF, WebP, AVIF, JPEG XL, BMP and ICO images from a buffer or a `ReadableStream` into `VideoFrame`s, frame by
  frame for animations, with the timestamp and duration of each frame, `frameCount` and `repetitionCount`,
  `isTypeSupported()`, `reset()`, `close()`, track selection, `transfer` and the error cases of the standard. Data
  from a stream is decoded as it arrives, so the tracks and early frames of an animation are known before the rest.
- The images are decoded by the sandboxed ImageDecoder process, never in the page's process. The process can now
  also decode further frames of an animation for the page itself, not only for the compositor.
- WebCodecs WPT: `image-decoder` 18 of 47 in windows and in workers (the others need multiple AVIF tracks, YUV
  output or JPEG EXIF orientation), `image-decoder-animated-zero-delay` 2 of 2, and the four ImageDecoder crash
  tests pass; `transfering` now passes all three ImageDecoder checks. New test for the API, its error cases,
  animated GIFs and streams. The full LibWeb test suite and the Rust workspace tests pass.

### Web platform: createImageBitmap() of a VideoFrame
- `createImageBitmap()` takes a `VideoFrame`: the bitmap is a copy of its visible pixels at its display size, which
  the source rectangle and the resize options are given in. A closed frame is rejected with `InvalidStateError`.
- WebCodecs WPT: `videoFrame-createImageBitmap` 3 of 3 (the variant that needs a VP9 encoder still fails) and
  `videoFrame-alpha` 2 of 2 now pass. The full LibWeb test suite (20,611 tests) passes.

### Web platform: View Transitions, stage 4 (between documents)
- New `@view-transition { navigation: auto; types: … }` rule, also inside matching `@media` and `@supports`, exposed
  in the CSSOM as `CSSViewTransitionRule` with `navigation` and `types`. Invalid preludes and values are dropped.
- New `pagereveal` event (`PageRevealEvent`), fired at a document's first rendering update and again when it comes back
  from the back/forward cache, and `pageswap`, fired at the old document before a navigation replaces it.
- When a same-origin navigation goes from a revealed document to another one and both opt in with
  `navigation: auto`, the old document captures its state at its next rendering update, the navigation continues, and
  the new document runs the transition from those captures: `pageswap.viewTransition` and
  `pagereveal.viewTransition` are the two transitions, `document.activeViewTransition` is the new one, and the page's
  own `::view-transition-*` styles apply. Traversals and reloads started from the browser UI, cross-origin
  navigations, hidden documents and documents that do not opt in get no transition. A capture that does not happen
  within 4 seconds is skipped so that the navigation never waits for it.
- Tested with new tests for the rule and for navigations in a frame (16 of 16 runs) and in the browser; the full
  LibWeb test suite (20,607 tests) and the Rust workspace tests pass.

### Web platform: View Transitions, active types, activation and redirects
- New `:active-view-transition`, which matches the document element while its document has an active view transition,
  and `:active-view-transition-type(<custom-ident>)`, which matches it while that transition has the type. The types
  come from `startViewTransition({ types })`, which kept them nowhere until now, or from the `types` of
  `@view-transition`. Selectors that use them are invalidated when the transition starts and ends. The form with a
  list of types, `:active-view-transition-type(a, b)`, is not parsed yet.
- `pageswap` now carries the `activation` of a same-origin navigation: its navigation type, the entry it leaves and the
  entry it goes to.
- A navigation that went through another origin on its way, through redirects, gets no view transition and no
  `activation`, so neither document learns about the other. Both the outgoing and the incoming document check it.
- Tested with new tests for the pseudo-classes, the activation and a navigation through a cross-origin redirect (160
  of 160 runs); the full LibWeb test suite (20,608 tests) and the Rust workspace tests pass. The suite also found a
  crash where a document without a current entry yet would have been asked for one, fixed before it was committed.

## 2026.48.200 – 2026-12-10

### Fix: crash on a fragment navigation right after a page loads
- A fragment navigation (for example `location.hash = 'x'`) that reached a freshly loaded page in the short moment
  between its activation and the queued update of its session history could crash the page's process. It now waits
  for that update, which runs first on the same task source. Seen once in five runs of the view-source test under
  full load; with the fix, 25 runs under load and the full LibWeb test suite (20,602 tests) pass.

### Web platform: View Transitions, stage 1 (captures)
- `document.startViewTransition()` now captures real images of the old and the new state: the root as the viewport
  shows it, and an element with a `view-transition-name` alone, as its own stacking context without what paints around
  it, instead of a 1×1 placeholder. The recording of one stacking context is a new mode of the display list recorder
  that leaves out the canvas, the overlays and the reuse of the last frame, and the compositor rasterizes it.
- Fixes a read of an uninitialized pointer where a `::view-transition-new()` pseudo-element was not found.

### Web platform: View Transitions, stage 2 (visible transitions)
- Same-document view transitions are now drawn: above the page, each named element's group moves and resizes from its
  old place to its new one, its old image fades out and its new image fades in, and the page's old image fades over
  the live new page, with the default 0.25 s ease of the user agent stylesheet. The elements being captured are hidden
  meanwhile, as their pseudo-elements show them.
- A transition started on a page with nothing else to render now runs: starting one asks for a rendering update, and
  each frame of it asks for the next, so `ready` and `finished` no longer wait for some other change on the page.
- Captures are drawn scrolled as the page is: the compositor rasterizes them with the document's scroll offsets
  instead of unscrolled, which showed the top of a scrolled page and cut elements at the wrong place.
- The capture of the page includes its canvas colour, so its text is smoothed as on screen instead of against a
  transparent surface; the live page is not captured again on every frame.
- The API stays behind the experimental interfaces switch until author animations work. Still open: author
  animations on the pseudo-elements (`animation: none`, own keyframes and durations),
  `mix-blend-mode: plus-lighter`, and parts of an element outside the viewport, which a capture still leaves out.

### Web platform: View Transitions, stage 3a (styles of the pseudo-elements)
- A rule for `::view-transition-group(name)`, `-image-pair()`, `-old()` or `-new()` now styles the pseudo-elements of
  that view transition name only; before, every such rule applied to the pseudo-elements of every name, so one
  element's `animation: none` or duration reached all others. `getComputedStyle()` reads them by name as well.
- The rules a view transition writes for its pseudo-elements now reach the cascade: the document's dynamic view
  transition style sheet was never handed to the style engine. Each group gets its size and place, the default
  group, fade and blend animations are named on the right pseudo-elements, and the page's own rules win over them.
- The group rules and keyframes are written with valid values (`width`, `height` in px, `transform: translate()`)
  instead of placeholder words, and a group's rule is written again only where its element moved or resized.

### Web platform: View Transitions, stage 3b (the page's own animations), now on by default
- `document.startViewTransition()` and `document.activeViewTransition` are exposed to pages, no longer only behind the
  experimental interfaces switch. The Level 2 form `startViewTransition({ update, types })` is accepted as well; the
  types are not kept yet.
- The animations the style of `::view-transition-group()`, `-old()` and `-new()` names are run as the transition is
  drawn: their duration, delay, timing function, iteration count, direction and fill mode, `animation: none`, and the
  page's own `@keyframes` for `opacity` and `transform` (translations, also in percent of the image, and scales),
  each interval with the easing its keyframe declares. The transition lasts until the last of these animations ends,
  instead of a fixed 0.25 s.
- Images keep the opacity their style gives them.
- Still open: rotations and skews (an image shows the bounds of its turned box), `mix-blend-mode: plus-lighter`, the
  transition types and `:active-view-transition-type()`, and the image pair and images inheriting their group's
  animation timing in the style engine itself (until then, an image animation whose own timing is left at the initial
  values takes its group's).

## 2026.48.199 – 2026-12-10

### Faster JavaScript: class fields set up in the constructor's own code
- Classes without a base class whose instances get fields or private methods now set them up as the first step of
  the constructor's bytecode instead of in a separate runtime step before it. The JIT can then inline such
  constructors and create the object with all its fields at once, also for classes with private methods. JetStream
  raytrace with private fields takes about 40 % less time in the js shell (160 → 93 ms per iteration), with public
  fields about 23 % less (66 → 51 ms).
- Checked with test262 (classes, `super`, `new.target`, `Reflect.construct`, `new`) in seven JIT modes, the LibJS
  runtime, bytecode and JIT tests: no differences to before.

### Faster JavaScript: `String.prototype.match` with a regular expression
- `str.match(re)` with an unchanged RegExp now goes straight to the matcher instead of calling
  `RegExp.prototype[Symbol.match]` as a function and building the flags string first. A failed match costs about
  a third of before; JetStream OfflineAssembler, whose lexer calls `match()` for every token, takes 34 % less time in
  the js shell (149 → 99 ms per iteration), UniPoker 8 % less.
- Pages that change `exec`, the flag getters or `Symbol.match` still get exactly the steps of the standard; checked
  with test262 (`RegExp`, `String.prototype.match`, `matchAll`, `replace`, `split`, Annex B) and the LibJS tests.
- The arrays that `exec()` and `match()` return keep `index`, `input`, `groups` and `indices` in their own memory
  instead of a separate block, one allocation less per match (successful `exec()` calls about 12 % faster).
- `for (x of generator)`, spreading and destructuring a generator no longer call `Iterator.prototype[Symbol.iterator]`
  as a function, since it only returns the generator itself.

### Faster regular expressions: `test()` with `g` or `y`, and the first character
- `re.test(str)` on an unchanged RegExp with the `g` or `y` flag no longer builds the match result array that it throws
  away; `lastIndex` is still read and written as the standard says.
- Every regular expression that is not case-insensitive learns which characters a match can start with, also across
  alternatives like `--|\+\+|=>|\??\.`, and skips start positions (and sticky attempts) whose character cannot start a
  match, without starting the matcher. A failing sticky `test()` of the JavaScript tokenizer in JetStream js-tokens
  costs 94 instead of 238 ns; js-tokens takes 17 % less time in the js shell (97 → 81 ms per iteration).
- Checked with test262 (`RegExp`, regular expression literals, `match`, `matchAll`, `replace`, `replaceAll`,
  `search`, `split`, Annex B), the LibJS tests, and about 100,000 random patterns with random inputs, flags and
  `lastIndex` values, whose results are identical to before.
- `Map` and `Set` hash string keys four characters at a time: lookups with longer string keys take about 20 % less
  time.

## 2026.48.198 – 2026-12-10

### Web platform: WebCodecs, first building blocks
- `EncodedVideoChunk`, `EncodedAudioChunk` and `VideoColorSpace` from the WebCodecs standard are there, in pages and
  in dedicated workers, with the transfer list that hands a buffer over without a copy. They are the parts of encoded
  media that the video and audio decoders of WebCodecs, which follow, take and give back.
- Checked with the Web Platform Tests of these interfaces, in a page and in a worker.

### Web platform: WebCodecs VideoFrame and AudioData
- `VideoFrame` is there: a frame can be made from an image, a canvas, an `ImageBitmap`, a video at its current
  position, another frame, or from raw pixels in any of the 23 pixel formats of the standard (I420, I422, I444 with
  10 and 12 bit and alpha variants, NV12, RGBA, RGBX, BGRA, BGRX), with a visible rectangle, display size, rotation
  and mirroring. `copyTo()` and `allocationSize()` hand the planes out in their own layout or converted to RGB, also
  into Display P3; `clone()` and `close()` work as the standard says.
- A `VideoFrame` can be drawn onto a canvas with `drawImage()` and used for `createPattern()`, turned and mirrored as
  its rotation and flip say. `createImageBitmap()` does not take one yet.
- Checked with twelve imported Web Platform Test files (853 of 856 checks pass; the rest need `createImageBitmap()`
  from a frame or a CSS image value).
- `AudioData` is there too: raw audio in the eight sample formats of the standard (8, 16 and 32 bit integers and
  32 bit floats, interleaved or one plane per channel), with `copyTo()` that hands out one channel or all of them and
  converts between every pair of formats, `allocationSize()`, `clone()` and `close()`. Checked with the Web Platform
  Tests of `AudioData`.
- `VideoFrame`, `AudioData`, `EncodedVideoChunk` and `EncodedAudioChunk` can be sent to a worker or another window
  with `postMessage()` or copied with `structuredClone()`; frames and audio can also be handed over in the transfer
  list, which closes them on the sending side. Like in the standard, none of them can be put into storage such as
  `history.pushState()`. Data that arrives damaged is rejected instead of being read past its end.

### Web platform: WebCodecs VideoDecoder and AudioDecoder
- `VideoDecoder` and `AudioDecoder` are there, in pages and in dedicated workers: `configure()`, `decode()`,
  `flush()`, `reset()`, `close()`, `decodeQueueSize` with the `dequeue` event, and `isConfigSupported()`, which says
  whether a codec string of the WebCodecs codec registry decodes and hands back a copy of the configuration.
- Video decodes VP8, VP9, AV1 and H.264 (where the system has a decoder for it) into `VideoFrame`s with the display
  aspect, rotation and mirroring of the configuration; audio decodes AAC, MP3, Opus, Vorbis, FLAC, A-law, µ-law and
  linear PCM into `AudioData` with 32-bit float samples, one `AudioData` for each chunk.
- The decoding runs in the media server process, away from the page, each decoder on its own thread, with limits on
  how many decoders a page opens and how much data it queues. A decoder that a page no longer reaches goes away with
  its work.
- Errors behave as the standard says: a delta chunk first is a `DataError`, an unknown codec closes the decoder with
  `NotSupportedError`, damaged or empty data with `EncodingError`; `reset()` rejects waiting flushes with `AbortError`
  and drops output and errors that were still queued. A new `configure()` first hands out what the earlier
  configuration decoded.
- `optimizeForLatency` makes every picture come out as soon as it is decoded, without the delay that decoding
  pictures in parallel or in presentation order takes; the video decoders of the media server and of the hardware
  decoding process take this option.
- An H.264 codec string given to a decoder must name a known profile and level; one of a future profile is not
  supported.
- Checked with the Web Platform Tests of both decoders and with the codec-specific ones for every codec, against the
  WPT media files (VP8, VP9 and AV1 pass completely). Still different from other browsers: the first timestamp of
  Opus with a negative timestamp, of Vorbis with a positive one, and FLAC, whose decoder hands out audio only at the
  end. Fedora's system H.264 decoder (OpenH264) holds back one picture even in low-latency mode.

### Web platform: mask-border
- `mask-border` and its longhands `mask-border-source`, `-slice`, `-width`, `-outset`, `-repeat` and `-mode` from
  CSS Masking are there: an image cut into nine pieces, like `border-image`, masks the element and its descendants.
  The middle piece lets everything through unless `fill` is given, what lies outside the mask border image area is
  masked away, `luminance` takes the lightness of the image instead of its alpha, and an image that cannot be shown
  does not mask the element. Raster images, SVG images and gradients work, also together with `mask-image`.
- The `mask` shorthand resets `mask-border`, as the standard says, and `mask` serializes to the empty string while
  `mask-border` is set.
- Checked with the Web Platform Tests of the `mask` shorthand reset and of inheritance (all pass) and with new
  reference tests, also for changes after the page is shown.

### Tests: stored file system handles
- The unit tests of the storage format now hold frozen records of `FileSystemHandle`, `FileSystemFileHandle` and
  `FileSystemDirectoryHandle`, which a page can keep in IndexedDB, and check that they decode and encode to the same
  bytes, so a later change of the format cannot lose stored handles unnoticed.

### Fix: negative 64-bit integers given to web interfaces
- A negative number passed where a web interface takes a 64-bit integer (`long long`, such as a media timestamp)
  became 0, and one passed as an unsigned 64-bit integer became the largest value, because the conversion rounded on
  the way. Both now wrap around exactly as the Web IDL standard says, in every interface.

## 2026.48.197 – 2026-12-10

### Web platform: Navigation API focus and trusted events
- After a navigation that a page intercepted with `navigation.intercept()` finishes, the browser now moves the focus
  to the first element with `autofocus` in the new content, as the standard asks, and only falls back to the page
  body when there is none; Tab then continues from there. Single-page apps that rely on it (a search field that
  should have the cursor after switching views, for one) now behave as in Chrome.
- The `currententrychange`, `navigatesuccess`, `navigateerror` and `dispose` events the browser fires now report
  `isTrusted: true`, as events the browser fires do, so scripts that ignore untrusted events no longer drop them.
- Checked with seven newly imported Web Platform Tests on focus reset and one on the `currententrychange` event's
  properties, plus all Navigation API tests; on wpt.live every test of the `currententrychange-event`,
  `per-entry-events` and `updateCurrentEntry-method` folders that ran passes.

### Web platform: Storage Access API
- Cookies of a website embedded in another are kept apart per top-level site, so an embedded login, comment box or
  video player did not know the user there, and nothing let the user change that. Now a frame can call
  `document.requestStorageAccess()` from a click or key press, and the browser asks: "Cookies einer eingebetteten
  Seite erlauben?", naming both websites. Allowing lets that website use its own cookies under that one top-level
  site, for 30 days or until the browser quits; refusing holds for the tab. `document.hasStorageAccess()` reports a
  grant, and `navigator.permissions.query({ name: "storage-access" })` answers too.
- Like Chrome, Firefox and Safari, the browser offers it only to secure pages that are neither opaque nor sandboxed
  without `allow-storage-access-by-user-activation`, and only where the `storage-access` permissions policy allows it.
  The browser process decides from what it knows of the asking frame, keeps the grants in the cookie database (a table
  of their own, which an earlier version ignores), and holds a page to the user activation it delivered itself. A
  frame without activation gets no prompt, only an existing grant. Deleting the data of either website ends a grant;
  a private window's grants end with it, and the banking window grants none.
- Checked with a unit test of the cookie jar (a grant, its storage across restarts, its end when site data is
  deleted), two new LibWeb tests (the steps of both methods, and a frame of another site that gets its own cookies
  only after the grant) and the permission, sandbox, cookie and permissions policy tests.

### Web platform: battery status and more permission queries
- `navigator.getBattery()` (Battery Status API) now answers with a `BatteryManager` instead of an error. To keep the
  battery from identifying a user across sites, every page sees a fully charged battery on mains power, which is
  what the standard asks of a browser that does not report the real state, and Brave does the same. Frames get it only
  where the `battery` permissions policy allows it.
- `navigator.permissions.query()` now knows `screen-wake-lock` (granted where the page may take a wake lock, as
  `navigator.wakeLock.request()` takes it without asking) and `persistent-storage` (prompt). Before, both threw a
  `TypeError`, which bot checks of shops and parcel services log as a sign of a fake browser. Two more Web Platform
  Tests pass.
- Checked with a new LibWeb test for the Battery Status API, the extended permission query test, the Permissions API
  and Web Platform permission tests; the list of window properties now names `BatteryManager` and
  `CanvasCaptureMediaStreamTrack`.

### Cache Storage: writing a large entry no longer reads the old one back
- When a site stored a response in Cache Storage, the browser first read the entry it replaced from the profile
  database on its main thread, only to compare it, although no one uses that value for caches. A replaced response of
  tens of megabytes cost that much reading on every write; now the browser writes only.

### Service workers: answers stream to the page
- A response a service worker answered a fetch with reached the page only once the worker had read its whole body.
  A body that never ends never arrived at all: server-sent events (`EventSource`), long polling and live feeds that a
  worker passes on with `respondWith(fetch(event.request))` hung, and large downloads and media through a worker
  started only after the last byte.
- The page now gets the status and headers at once and the bytes as the worker reads them, with the same flow control
  as a response from the network (the worker reads ahead at most 1 MiB beyond what the page took). A page that stops
  reading, or a response the browser does not use, stops the worker's reading too. A body the worker had in memory
  already, such as one from Cache Storage, still goes over in one piece.
- A worker that goes away while it streams a body now ends that body with an error instead of leaving the page waiting.
- Checked with three new service worker tests (an open stream from the worker, server-sent events through `fetch()`
  and through `EventSource`), the whole service worker suite (207 tests, no failures, the former known failure for
  streamed answers passes) and the LibWeb Fetch, Streams and ServiceWorker tests.

### Web platform: `canvas.captureStream()`
- A canvas can now be filmed as a video track: `captureStream(frameRequestRate)` returns a `MediaStream` with a
  `CanvasCaptureMediaStreamTrack` (`canvas`, `requestFrame()`), as the Media Capture from DOM Elements standard asks.
  Without a rate the track takes a frame whenever the canvas changes (at most 60 per second), with a rate at most that
  often, with rate 0 only after `requestFrame()`. Clones film the same canvas.
- The stream plays in `<video>`, goes into `MediaRecorder` (WebM with VP8) and into WebRTC calls, which is what screen
  recorders, drawing and whiteboard apps and in-browser video editors use.
- A canvas that is not origin-clean throws a `SecurityError`, and a canvas that becomes tainted later sends no more
  frames, so cross-origin images cannot leak through the stream. A negative rate throws `NotSupportedError`.
- Checked with a new LibWeb test (track type, settings, clone, rate 0, playback in a video element, VP8 recording) and
  the canvas, MediaCapture, MediaRecorder and WebRTC tests.

## 2026.48.196 – 2026-12-09

### Lists: markers no longer slow down as a page keeps making form controls
- Every `<input>`, `<textarea>`, `<select>` and media element brings its own hidden shadow tree, and the layout kept the
  counter styles of every such tree it had ever seen, also after the element was gone. Each list marker counted all of
  them before drawing its bullet or number. A page that keeps replacing list items with form controls, as to-do lists
  and mail or shop front ends do with `innerHTML`, therefore got slower with every update and kept the memory: in a
  test that redraws a list of 100 items with two inputs each 300 times, one round took 2.2 s at first and 4.3 s after
  five rounds in 2026.48.195, and kept growing.
- The layout now keeps a running count of the registered counter styles, so a marker costs the same however many
  shadow trees a page made, and forgets the counter styles of shadow trees that were collected. It looks for them only
  once the number of noted trees has doubled, so the clean-up costs a constant share per tree. The same test now takes
  the same time in every round.
- `innerHTML` itself was measured too: the markup of 100 such list items is built in about 0.25 ms, and what remains
  is creating the elements, the attribute steps the HTML standard asks for, and garbage collection.
- Checked with a new LibWeb reference test (markers of the document and of a live shadow tree keep their counter
  styles after hundreds of shadow trees were collected), a new unit test, the LibWeb test suite and the Rust tests.

### Navigation: a document replaced while it loads fires no load event
- A frame whose document starts a navigation while it is still being parsed, for example with an inline
  `location.href = …`, fired the load event of that old document before the new one arrived. The task that aborts the
  old document waits for the navigation's checks, which include a round trip to the browser process, and the small
  document finished loading first. Gecko and Blink stop the old document as the navigation starts, so its frame fires
  only one load event, for the new document. Dumango now keeps the old document's load waiting while such a navigation
  is ongoing and fires no load event for a document whose load was aborted; a navigation that is dropped or refused
  lets the old document finish loading as before.
- Found with browseraudit.com, whose CSP tests ask the server for the result as soon as the frame loads: three tests
  that allow inline script and `eval` were reported as failed although the browser behaved correctly.
- Violation reports sent to a CSP `report-uri` named the blocked address `blocked_uri` instead of `blocked-uri` as CSP
  Level 3 defines it, so collectors that read the standard field got none.
- Checked with a new LibWeb test, the LibWeb test suite and browseraudit.com in Dumango and a fresh Firefox profile:
  431 tests in about 100 seconds in both browsers. The remaining warnings there are outdated test expectations that
  Firefox misses as well (`Content-Length` is a CORS-safelisted header today, old Referrer-Policy results, a manifest
  that no browser fetches without installing). The CSP `report-to` directive stays without delivery on purpose: like
  Brave, Dumango does not implement the Reporting API, which sends reports about the page and the browser to
  endpoints the site names; `report-uri` keeps working.

## 2026.48.195 – 2026-12-09

### Faster `#x in obj` and promise jobs without allocations
- `#x in obj` (the check whether an object has a private field or method) now has an inline cache like reading and
  writing private fields: the interpreter remembers per shape whether objects have the element, and the JIT answers
  with a constant after one shape check. Private elements live in the object's shape and are never inherited, so the
  shape alone decides; objects of other shapes, other evaluations of the class and primitives still take the full path
  (TypeError for primitives as before). A loop of 20 million checks takes 45 ms instead of 397 ms.
- The microtask queue of web pages is a ring buffer that only grows, so queueing and running a microtask allocates
  nothing once it reached its size (before: a new 1000-entry segment every 1000 microtasks). A promise job no longer
  wraps its steps in an extra GC function: the reused microtask keeps the job, its settings object and the active
  script itself and runs the steps of HostEnqueuePromiseJob directly. A job without settings object that throws no
  longer crashes when its exception is reported.
- Checked: style invalidation already works per class, id, attribute and subtree with an ancestor Bloom filter;
  profiling Speedometer TodoMVC-jQuery shows style updates at about 3 % of the time and `innerHTML` fragment parsing
  at 31 %, so the style engine was not changed. `await` already resumes directly without a wrapper promise, also for
  promises that are already settled.
- Measured with the release builds: Speedometer 3.1 9.83 and 9.83 instead of 9.32 and 9.62 (+4 %), JetStream 3
  unchanged within its spread, doxbee-promise +15 % in every run. The full LibWeb test suite passes (20,513 tests),
  as do the JIT test matrix, the LibJS tests and test262's private-name tests as before. A cold start with 36 pinned
  tabs and the update from 2026.48.194 work.

## 2026.48.194 – 2026-12-09

### Memory: freed memory goes back to the system, text caches are let go when idle
- On Linux the memory allocator (mimalloc) handed freed pages back with `MADV_FREE`. The kernel takes such pages only
  when the system runs short, so until then they keep counting in every process: in a browser that had been open for
  two hours they made up 688 MB of 4.4 GB, and in the Compositor up to 40 % of its memory. The system swaps before it
  takes them back, and the process lists look much bigger than what the browser uses. Freed pages now go back with
  `MADV_DONTNEED` after a second, which keeps the pages that a busy process frees and takes again at once, like the
  decay of jemalloc in Firefox. Windows already gave memory back this way.
- The Compositor keeps the glyphs that Skia rasterized for text, the fonts it opened for them and GPU resources that
  nothing holds any more. Every new site adds to them. When the Compositor has drawn nothing for a minute it now lets
  all of that go; the next frame rasterizes again what it draws.
- Checked with a soak test of 8 tabs on 20 sites with tabs unloaded and restored: the Compositor stayed at 249 MB
  instead of 337 MB after 24 minutes, with no memory left that is only marked as reclaimable. Heaptrack on the
  Compositor found no leak in the browser's own code, only these caches. Speedometer 3.1 and JetStream 3 are unchanged
  within the measurement spread.

### Diagnostics: dropped clicks leave a line in the journal
- A press or release of the primary mouse button that the page drops, so that a click does nothing, is now logged by
  the page process and the browser, with whether a drag held the mouse, at most five times a minute. It is rare and
  could not be reproduced after a restart, so the next time leaves evidence.

## 2026.48.193 – 2026-12-09

### Faster JavaScript and WebAssembly: profile-guided build, direct WebAssembly calls, faster await
- The RPM package is now built with link-time optimization and profile-guided optimization. An instrumented build
  first runs Speedometer 3.1, JetStream 3 and MotionMark 1.3.1 once and records where the time goes in every process
  (browser, page processes, Compositor); the release build then uses that profile to keep hot code together, inline
  along the paths actually taken and keep rarely used code small. The Rust parts (bytecode compiler, interpreter,
  JIT, WebAssembly) are optimized across crate boundaries as well. New build options `LADYBIRD_PGO` (`GENERATE`,
  `USE`) and `LADYBIRD_PGO_DIR`, and `Meta/pgo-train.py` records the profile. Only the instrumented build, which is
  never shipped, can start its helper processes without sandbox, which it needs to write the profile; the shipped
  build is unchanged in that respect. The Debian package uses link-time optimization only, as the compiler of the
  Debian build is another GCC version that cannot read the profile. The Windows package is built as before: with
  link-time optimization the linker leaves out template functions that the DLLs export, which needs a fix of its own.
- JetStream 3 in the browser (two alternating runs each, same machine): 65.2 for 2026.48.192, 67.9 for 2026.48.193
  (+4 %); async-fs +77 %, richards-wasm +40 %, doxbee-async +30 %, raytrace-private-class-fields +22 %,
  OfflineAssembler +17 %. Speedometer 3.1 (one run each): 8.96 → 9.27.
- Calls from JavaScript into compiled WebAssembly no longer enter the WebAssembly interpreter first: they jump straight
  into the compiled function through a lean entry, with fast conversions for `i32`, `f32` and `f64` arguments and
  results, and imported JavaScript functions return their results without a temporary list. A call from JavaScript
  takes about 40 ns instead of 66–71 ns, an import call about 84 ns instead of 106–112 ns, and JetStream richards-wasm
  runs about 22 % faster in the js shell. Traps, exceptions, stack overflow checks, re-entrancy, `BigInt` for `i64` and
  multiple results behave as before (new tests for each).
- `await` resumes the waiting async function or async generator directly from its promise reaction: no closures and no
  new reaction records per `await`, the saved execution context lives in the function itself, and a value that is
  already settled resumes it with a single job, exactly in the order the specification gives. In the js shell
  async-fs takes 35 % less time and doxbee-async 26 % less. Error stacks no longer end in two `<unknown>` frames
  that came from the internal functions of the old `await`.
- Classes with private methods or accessors now also use the cached shape transitions for their instance fields
  (raytrace with private class fields 18 % less time), and regular expression literals keep their compiled pattern in
  the compiled script instead of looking it up on every evaluation (OfflineAssembler 5 % less).
- JavaScript Promise Integration for WebAssembly (JSPI) is not part of this release: it needs separate native stacks
  that the garbage collector scans while they are suspended, on Linux and Windows, which is a larger change of its own.
- Checked with test262 (no change against the previous release in 52,224 tests), test-js, test-wasm, the LibWeb tests
  and JetStream before and after (see Documentation/Performance.md).

## 2026.48.192 – 2026-12-08

### Permissions API: "push" and "display-capture" can be queried
- `navigator.permissions.query()` knew only `geolocation`, `camera`, `microphone` and `notifications` and rejected
  every other name with a TypeError, also for features the browser has. It now also answers `push` (the state of the
  notifications permission, as `PushManager.permissionState()` reports it, Push API) and `display-capture` (`prompt`,
  or `denied` outside a secure context or where Permissions Policy forbids the feature, Screen Capture spec: screen
  sharing asks every time and never stays granted). Change events of a `push` status follow the notifications
  permission.
- Found while checking the PLZ field of DHL's parcel tracking, whose scripts query many permission names. The PLZ
  check itself is refused by DHL's server for Dumango and also for a fresh Firefox profile; only Chromium got through
  in the same test, so it is not fixed by this change.
- Checked with a new LibWeb test and the imported WPT `permissions/all-permissions.html` (two more passes).

### Web platform: recording, WebP export, form range selectors, persistent storage, screen wake lock
- Checked the browser with html5test (545 of 588 points before), the caniuse feature tests, CreepJS, bot.sannysoft
  and the Ladybird results on wpt.fyi, each in a separate test profile, and ranked the gaps by how many real sites
  use them. The user agent is unchanged.
- `MediaRecorder` and `BlobEvent` (MediaStream Recording): records audio as WebM with Opus and, where the browser has
  libvpx, video with VP8, from the microphone, the camera, screen sharing and Web Audio
  (`MediaStreamAudioDestinationNode`). `start(timeslice)`, `requestData()`, `pause()`, `resume()` and `stop()` with
  the events of the specification; `isTypeSupported()` answers `audio/webm`, `video/webm` and their codecs. The
  recording is written as a live WebM stream, so every `dataavailable` blob can be appended to the ones before it.
  A track added to or removed from the stream stops the recording with an `InvalidModificationError`, as specified.
  Voice messages in web messengers and recordings in meeting and learning sites now work instead of failing on a
  missing constructor.
- Canvas exports WebP: `toDataURL("image/webp", quality)`, `toBlob()` and `OffscreenCanvas.convertToBlob()` encode
  with libwebp, lossless at quality 1 and lossy below, with the canvas's color profile. Before, they fell back to PNG,
  which sites that pick WebP for smaller uploads did not expect.
- `:in-range` and `:out-of-range` match number, range, date and time inputs with a `min` or `max`, also for reversed
  time ranges, and are updated when the value, the limits or the type change (from upstream Ladybird, ported to this
  tree, with the WPT tests).
- `navigator.storage.persist()` and `persisted()` (Storage standard, from upstream Ladybird with the WPT tests).
- Screen Wake Lock API: `navigator.wakeLock.request("screen")` returns a `WakeLockSentinel` with `release()`,
  `released`, `type` and the `release` event. A lock is refused while the page is hidden, in a document that is not
  fully active and where Permissions Policy (`screen-wake-lock`, default `self`) forbids it, and all locks of a page
  are released when it is hidden or unloaded.
- The screen now really stays on: keeping the screen awake for a playing video did nothing on Linux and Windows. It
  now uses the `org.freedesktop.ScreenSaver` and `org.freedesktop.PowerManagement` inhibitors over D-Bus (or the
  desktop portal) on Linux and power requests on Windows, and while a page plays sound the computer does not go to sleep. A video in a background tab no
  longer keeps the screen on, unless it plays picture-in-picture (from upstream Ladybird, with German reasons shown
  by the system).
- Checked with new LibWeb tests for `MediaRecorder` (Web Audio recorded, paused, resumed, decoded again with the
  right length), `BlobEvent`, WebP export and the wake lock, the imported WPT tests and the full LibWeb test suite.

## 2026.48.191 – 2026-12-08

### WebRTC: Threema Web connects after the QR code scan
- Threema Web still stopped at 60 % after the QR code was scanned with the Android app. Once the connection was
  handed over to WebRTC it creates its data channel and keys the encryption of that channel to `RTCDataChannel.id`
  right away. That id was `null` until the channel opened, so the browser encrypted for a different channel than the
  phone and the phone could not read the first message.
- `createDataChannel()` now gives a channel its id as soon as the DTLS role is negotiated (RFC 8832, section 6: even
  ids for the DTLS client, odd ones for the server), as the specification asks, and it is the stream the channel opens
  on. Channels created before that get their id when the association opens them. A negotiated id that another open
  channel uses, or one past `maxChannels`, throws an OperationError.
- Checked with a loopback of Threema Web's handshake and a new LibWeb test.

### WebRTC: TURN over TCP and TLS no longer fails every other time
- On mobile data Threema Web often stayed at 60 % when it reconnected by itself, until a fresh session was started.
  ICE asks every TURN server for a server reflexive address too, from another socket than its TURN client, and the
  bridge to a TURN server over TCP or TLS answered whichever socket came first. When the binding request won, the TURN
  client's allocation was never passed on, so the connection got no relay candidate, and on mobile data no way to the
  phone. The answer also gave a server reflexive candidate with the address of the TCP connection, which no peer could
  reach over UDP.
- The bridge now waits for the TURN client's first allocation and leaves binding requests unanswered.
- Checked with Threema Web reconnecting after the phone switched from Wi-Fi to mobile data, eight gatherings in a row
  that each got both relay candidates (before, about every other one got none) and the unit test of the bridge.

## 2026.48.190 – 2026-12-08

### In short
- Phishing protection works from the first start: the browser brings the lists of Phishing.Database and URLhaus as of
  its build, and a new profile is protected before the first update. The settings show how old the lists are and warn
  when they are older than three days.
- A free online check of Quad9 (Switzerland, no key, no account) asks for the host name of each page and of every
  redirect to another host, on by default and to be turned off in the settings; it stays off in profiles whose
  automatic connections were turned off, as in the installer. The banking window waits for the answer before it
  follows a redirect.
- `Clear-Site-Data` works: `"cookies"`, `"storage"`, `"cache"` and `"*"` clear what the standard names, before the page
  sees the response.
- On Linux, the renderers, the image and video decoders run in user, PID and network namespaces of their own, the
  network service in user and PID namespaces, on top of seccomp and Landlock.
- A security gate: `Meta/security-gate.py` runs the tests of the sandboxes, the phishing protection, the banking window
  and Clear-Site-Data, and `sign_releases.py` adds no release without its record for Linux, and for Windows when the
  release brings a Windows installer.

### Phishing protection from the first start
- The build downloads the lists of Phishing.Database (MIT) and URLhaus (CC0) and ships them with the browser, with the
  time they were taken. At its start the browser copies them into a profile whose own lists are missing or older; the
  next update replaces them as before. OpenPhish is not shipped, as its terms allow no redistribution.
- The settings show the time of the oldest list, mark lists that came with the browser, and warn when a list is older
  than three days. Outdated lists still protect.

### Online check without a key
- Quad9 answers a DNS query for a blocked host with NXDOMAIN and no authority records. The browser asks over
  DNS-over-HTTPS (RFC 8484) for the host name alone, without path, query, cookies or other credentials, and caches the
  answers (blocked for an hour, harmless for half an hour). IP addresses, `localhost`, single labels and local names
  (`.local`, `.internal`, `.lan`, `.home.arpa`, `.test`) are never sent.
- The check runs beside the local lists and, with a key of one's own, Google Safe Browsing; the warning page names the
  source that found the page. Without an answer from Quad9 pages load as the local lists allow.
- The banking window checks a redirect to another host online before it fetches it, and stops on a match. Normal
  windows check such a redirect while the page loads and show the warning when the answer comes.
- The check is on by default. A profile whose automatic connections were turned off, as the privacy page of the
  Windows installer offers, has it off until it is turned on; the installer's page now names it.

### Clear-Site-Data
- The network service reads `Clear-Site-Data` (as a structured field list, RFC 9651) on responses from potentially
  trustworthy URLs that were fetched with credentials, after it stored their cookies. `"cache"` removes the entries of
  the origin from the disk cache and the memory caches of its pages, `"cookies"` the cookies of the registrable domain,
  `"storage"` local and session storage, IndexedDB, Cache Storage, service workers and the origin private file system
  of the origin. `"executionContexts"` is not supported, as in Firefox and Chrome.
- A response that a page of another site fetches clears no cookies and no storage: with storage partitioning it speaks
  for its partition only, and the browser clears by origin. WPT `clear-site-data` (over HTTPS): 97 of 115 subtests
  instead of 49 of 111.

### Linux: namespaces for the helper processes
- WebContent, ImageDecoder and VideoDecoderServer start in new user, PID and network namespaces: they see no other
  process and have no network device but loopback. RequestServer starts in new user and PID namespaces and keeps the
  network. Where a system forbids unprivileged user namespaces, they start as before with seccomp and Landlock alone.
- The Hub is not dumpable, to keep other programs out of its memory, so a child sharing its memory could not write the
  maps of its user namespace. A child that gets namespaces starts with a copy of the memory instead, makes only that
  copy dumpable and reports a failure through a pipe that closes on exec().
- The DEB and RPM packages install an AppArmor profile for Ubuntu 24.04 and later, which allows the browser user
  namespaces without other restrictions.

### Security gate for releases
- `test-webdriver-security-gate.py` checks with fresh profiles that the shipped lists protect without network, that
  outdated lists are shown and still block, that the online check blocks what it names, sends only the host and can be
  turned off, that pages load when it does not answer, that Clear-Site-Data removes cookies and storage, and on Linux
  that renderer and network service run under seccomp without capabilities in their own namespaces.
- `Meta/security-gate.py --build-dir … --version …` runs it together with the sandbox tests (`TestLibSandbox`,
  `TestResourceMapSandbox`, on Windows `TestWindowsSandbox`), `TestSafeBrowsing`, `TestBankingSites`,
  `TestClearSiteData`, `TestCookieResponses` and the WebDriver tests of phishing protection and banking window.

## 2026.48.189 – 2026-12-08

### In short
- Promise-heavy and async code is faster: resolving a promise with another promise, as every `.then()` callback that
  returns a promise does, takes 21 % less time in JetStream doxbee-promise; async generators (`for await`) 8 % less in
  async-fs.
- Pages that create many documents, such as with `DOMParser`, and string replacements in templates with characters
  outside Latin-1 are faster.
- Promise jobs in web pages cost half as much: JetStream doxbee-promise runs a round in 92 ms instead of 194 ms in the
  browser.
- `Documentation/Performance.md` has the new measurements: in the browser doxbee-promise rose by 55 %, async-fs by 35 %
  and doxbee-async by 16 %, while the totals of Speedometer and JetStream stay within their spread, and it lists the
  larger engine changes that the remaining gap to Firefox needs.

### Web pages: cheaper promise jobs
- In a page, every promise job went through the HTML event loop as a new microtask object, and every promise reaction
  made a new record of the incumbent settings object and the active script for its callback. These records never
  change after they are made, so callbacks with the same incumbent settings object and active script now share one,
  and the event loop reuses the microtask objects that ran instead of allocating new ones (the next one gets a new task
  id, as before). Together with the engine changes above, a round of JetStream doxbee-promise in the browser takes
  92 ms instead of 194 ms with 2026.48.188.

### JavaScript: promises resolved with promises
- When a promise is resolved with a native promise whose `then` is the original `Promise.prototype.then`, the engine no
  longer calls `then` through its full steps. Those steps would create two resolving functions, two job callbacks and
  a result promise that nothing can ever see, since the resolving functions return `undefined` and never throw. The
  reactions now settle the waiting promise directly, in the realm the resolving functions would have had, and fall
  back to creating the functions where a rejection could reach the host's tracking of unhandled rejections. The order
  of jobs, the species lookup of `constructor` and `Symbol.species` (with any getters) and every error stay as the
  standard and the thenable-curtailment proposal describe.
- `AsyncGenerator.prototype.next`, `return` and `throw` no longer create resolving functions for the promise they
  return; the generator settles it directly where that cannot run code, and creates the functions otherwise.
- Checked with the test262 tests of Promise, async functions, async generators, `for await` and AsyncFromSyncIterator
  (3285 tests, same results as before) and own tests of the job order against Node.js. Measured in the `js` shell,
  alternating runs: doxbee-promise 7.7 s to 6.1 s, async-fs 11.1 s to 10.1 s.

### Web: documents and string search
- Every new document parsed an empty style sheet for view transitions in its constructor. The sheet is now created
  when a view transition first needs it, which makes `DOMParser.parseFromString()` with small templates about 10 %
  faster (Speedometer's TodoMVC spends a quarter of its time there). The view transition tests pass unchanged.
- `indexOf`, `includes`, `replace` and the other string searches compared a needle stored as one byte per character
  with a text stored as UTF-16 (or the other way round) by building a substring at every position. They now compare
  the code units directly: replacing `{{placeholders}}` in a template with a character such as `❯` takes 13 % less
  time. test262 String tests unchanged (1337 passed).

## 2026.48.188 – 2026-12-08

### In short
- Clicks in a tab no longer stop working after the release of a mouse button never reached the page, as could happen
  when signing in on Amazon: the tab no longer stays in a hidden drag that swallows every click, even after a reload.
- A search or link on a page that was open for a while no longer waits for a silently dead HTTP/2 connection.

### Clicks keep working when a mouse release never reaches the page
- After signing in on Amazon, no link in that tab reacted to clicks any more, while a new tab worked. One way a tab
  gets into that state: the release of a mouse press never reaches the page, because a popup, a context menu, another
  window or a tab switch took it. The page then still thought the button was held. The next move of the mouse began a
  drag-and-drop of the link or text under it, and while a drag runs, the HTML standard suppresses mouse input, so
  clicks were swallowed; a pointer capture or a text selection could stay stuck the same way.
- Now, as in Chrome and Firefox, a drag only begins while the primary button is held. A move with no button held ends a
  press whose release went missing: a drag it began is cancelled (`dragend` with `dropEffect` "none"), a pointer
  capture is released implicitly (`lostpointercapture`), and the selection stops following the pointer. A new press
  of the primary button always ends a drag that is still running and then goes to the page as a normal click, so no
  state can swallow every click of a tab.
- A tab that is hidden while a button is held (switched, closed or put to sleep) cancels that press (`pointercancel`),
  instead of leaving the page waiting for its release.
- Checked with the new LibWeb test `HTML/drag-and-drop-lost-mouse-release.html`, a real window on X11 (press on a
  link, switch tabs while holding it, release, return, click) and the full LibWeb test suite. The code is shared by
  Linux and Windows.

### Network: a search on a long open page no longer waits for a dead connection
- A request on an HTTP/2 connection that has received nothing for 10 seconds now sends a PING with it (RFC 9113,
  section 6.7), as Chrome and Firefox check a quiet connection. If nothing at all comes back within 8 seconds, the
  connection counts as dead, and the network process sends the request again on a new connection. Before, a click on
  an Amazon search suggestion after a while of reading could wait for the operating system's TCP timeout, because
  the connection had died without notice on the way, for example in a router.
- Checked with a proxy that silently stops forwarding an open connection: the suggestion's search loads within a few
  seconds. The change is a patch of the bundled curl and works the same on Linux and Windows.

### Benchmarks of 2026.48.187 against Firefox and Brave
- Three runs each of Speedometer 3.1, JetStream 3 and MotionMark 1.3.1 with fresh profiles on an idle machine:
  Dumango 2026.48.187 reaches 46 % of Firefox in Speedometer (9.01), 42 % in JetStream (66.7) and 138 % in MotionMark
  (765); against 2026.48.185 that is 7 % more in Speedometer and 4 % more in JetStream. Details and the subtests
  furthest behind are in Documentation/Performance.md.

## 2026.48.187 – 2026-12-07

### In short
- Threema Web and other WebRTC data channel apps connect again, also on networks that only allow TURN over TCP or TLS.
- Faster calls from JavaScript into WebAssembly, canvas readbacks without a round trip to the Compositor where
  possible, and a canvas read right after the browser starts gives its real pixels.
- `popover="hint"`, service worker navigation preload and the content blocker CI test now pass their tests.

### WebRTC: Threema Web and other data channel apps connect again
- Threema Web stopped at 60 % after the QR code was scanned with the Android app. Once its signalling data channel was
  open it read `RTCPeerConnection.sctp.maxMessageSize`, but `sctp` was always `null`, so handing the connection over to
  WebRTC threw and never finished.
- `RTCPeerConnection.sctp` is now an `RTCSctpTransport` once an answer negotiates data channels, with `state`
  ("connecting", "connected", "closed"), `maxChannels`, `transport` and `maxMessageSize` worked out from the peer's
  `max-message-size` as the specification describes (64 KiB unless both sides allow more). `send()` refuses a larger
  message with a TypeError instead of letting the helper close the channel.
- `RTCDtlsTransport` has `state` and `iceTransport`, `RTCIceTransport` has `state`, `gatheringState` and `component`,
  each with its `statechange` events.
- `negotiationneeded` follows the negotiation-needed flag of the specification: it fires once, only when the operations
  chain is empty and the connection is stable, and again only when something is left to negotiate. Before, the first
  data channel fired it twice, so pages started two offers at once and one of them failed.
- Checked with a loopback of the handshake Threema Web uses (pre-negotiated channel, offer from the page), a new
  LibWeb test and the existing WebRTC tests.

### WebAssembly: faster calls from JavaScript
- Exports that Emscripten builds call through a lazy wrapper, which replaces itself with the export on its first call,
  now get the JIT's direct native call instead of the generic call path: a call site that saw several callees keeps
  its latest one in its call feedback, and compiled code calls it directly behind a check of the callee, taking the
  generic path for any other callee without leaving compiled code.
- Every call from JavaScript into WebAssembly no longer asks thread-locals for the stack limit and the large call
  images: the store keeps both, which saves two `__tls_get_addr()` calls and a RefCell check per call.
- JetStream 3 richards-wasm, which calls into WebAssembly about two million times per iteration: 22.4 → 30.2 points
  (+35 %); its call loop takes 135 ms instead of 215 ms. A plain call of an export from JavaScript is about 9 % faster.
- Checked with test262 (48,815 tests: 48,248 pass, no test that passed before fails), the LibJS tests in normal and
  JIT stress mode (9,262 pass), the JIT IR tests, the Rust workspace tests, the WebAssembly spec tests and the 144
  WebAssembly tests of test-web.

### Service workers: navigation preload passes all WPT tests
- `preloadResponse` resolves as soon as the response's headers are in. A body that breaks afterwards, such as one with
  broken chunked encoding, only errors the body's stream; before, the promise rejected. For this the network process
  hands a response whose body fails after a complete header block to the page as a response with an erroring body,
  as other browsers do, even when the error arrives in the same read as the headers. Errors the browser caused itself
  stay network errors.
- A redirect status without a Location header that the worker answers with `preloadResponse` keeps its body, so the
  page shows it, as WPT's `navigation-preload/redirect.https.html` expects.
- The worker reports the preload's resource timing in its own `performance` timeline, with the initiator type
  "navigation", the response's sizes and status, as the Service Worker specification asks.
- wpt.live `service-workers/service-worker/navigation-preload/`: 11 of 11 files pass (before 8 of 11). The WebDriver
  test `test-webdriver-service-worker-navigation-preload.py` now covers the broken body, the redirect without a target
  and the resource timing, so the CI keeps them working.

### Content blocker: the filter list CI test passes again
- `test-webdriver-content-blockers.py` failed on every run since the cookie banner setting with its "Mehr erfahren"
  link came first on the "Inhaltsblockierung" page: the test took the first disclosure link of the page, which is
  12 px by design, for the language list's link, which is 13 px. It now checks each of them by its own role.
- Checked with the real built-in lists as well: EasyList, EasyPrivacy, EasyList Germany and the five uBlock Origin lists
  download and load without an error (more than 150,000 rules), and the four other content blocker tests pass.

### HTML: popover="hint" follows the current specification
- Showing and hiding popovers now uses the algorithms of the current HTML standard: the topmost popover ancestor looks
  at the auto and hint popovers together, the document remembers the auto popover a hint stack belongs to (hint stack
  parent), and "hide popovers until" and "hide popover stack until" close exactly the popovers that are not related to
  the one being shown, clicked or hidden.
- Opening a hint no longer closes unrelated auto popovers, an auto popover opened from inside a hint is shown as a hint
  instead of closing the hint, clicking outside closes both kinds consistently, and hiding an auto popover closes only
  its own child popovers. Dialogs and fullscreen use the same steps.
- A popover can no longer be shown while another one is being shown or hidden (the specification's "showing popover"
  flag and "hiding popover nesting count"), which also ends the loops event handlers could cause before.
- New WPT tests: popover-hint-hierarchy, popover-light-dismiss-hint, popover-top-layer-nesting-hints,
  popover-types-with-hints, popover-invoking-attribute-hint and two crash tests; all popover, dialog, fullscreen,
  top layer, select and anchor tests still pass.

### Canvas: reading a canvas right after the browser starts
- A page that loads while the browser decides at start-up how its Compositor paints draws its canvases into a journal
  until the Compositor is up. Reading such a canvas back in that moment (`getImageData()`, `toDataURL()`, `toBlob()`,
  `drawImage()` of the canvas) gave transparent pixels. It now waits for the Compositor, as a synchronous XHR waits
  for its response: the event loop pauses and runs no script until then, for at most 10 seconds.
- A canvas that drew into its journal keeps recording into it for 15 seconds after it was replayed into the
  Compositor. If the browser replaces that first Compositor in the meantime (for example when GPU presentation turns
  out not to work), the canvas goes back to its journal and shows everything in the new one, instead of being
  cleared with `contextlost`/`contextrestored`.
- `test-webdriver-canvas-before-compositor.py` now also reads the canvas before the Compositor is up and checks the
  pixels and `toDataURL()`; the 598 canvas tests of test-web pass.

### Canvas: getImageData() after putImageData() without a round trip
- After putImageData() sets the whole canvas with pixels that are each opaque or transparent, the canvas keeps them as
  its readback, so the next getImageData() needs no synchronous round trip to the Compositor. Translucent pixels come
  back from premultiplication with rounding that depends on where the Compositor draws, so such canvases are still read
  back from the Compositor, and every result is bit for bit what the Compositor returns.
- A read, change and put animation of 300 small opaque canvases spends 2.4 times less time in getImageData().
- Checked with the 631 canvas and ImageData tests of test-web and a comparison of every cached readback with a forced
  readback from the Compositor.

### WebRTC: TURN over TCP and TLS
- Networks that let no UDP through to a TURN server stopped WebRTC connections from being relayed at all, since only
  TURN over UDP was used. Threema's TURN servers, for example, answer only over TCP and TLS on some networks, so Threema
  Web could not connect when the phone was on mobile data.
- `turn:…?transport=tcp` and `turns:` servers now work like in other browsers. The connection to the TURN server is made
  by RequestServer, with the browser's DNS settings, certificate checks and port limits, and it carries nothing but
  STUN and ChannelData messages (RFC 8656, section 3.1). It is refused in the banking window and while a proxy is
  configured, like all WebRTC traffic.
- Checked with relay-only data channels over Threema's TURN servers via TCP and TLS, and new unit tests.

## 2026.48.186 – 2026-12-07

### Benchmarks against Firefox and Brave
- Five runs each of Speedometer 3.1, JetStream 3 and MotionMark 1.3.1 in Dumango 2026.48.185, Firefox and Brave with
  fresh profiles are evaluated in Documentation/Performance.md, with medians, spread and the subtests furthest behind.
  The changes below go after the largest gaps.

### JavaScript: class fields as fast as ordinary properties
- Compiled code reads and writes private fields and calls private methods (`this.#x`) through the property caches like
  ordinary properties, instead of calling the interpreter for every access. It resolves the private name in the
  function's private environment and checks it against the key the cache saw, so objects of another evaluation of the
  same class, objects without the element and primitives still throw the TypeError the specification asks for.
  Methods with private accesses can now also be inlined.
- Constructors whose fields have literal initializers create objects with private fields in compiled code as they do
  with public ones.
- Defining the fields of a class (`x = 1; #y = 2;`) gives plain objects the shapes the first object got, instead of
  defining every field anew, also for initializers that compute their value, as long as they leave the object alone.
- JetStream 3 in the `js` shell, median of 20 iterations: raytrace-private-class-fields 8.3 s → 3.4 s (−59 %),
  raytrace-public-class-fields 1.93 s → 1.21 s (−37 %). Reading a private field in a loop is 50 times faster
  (465 ms → 9 ms for 10 million reads), creating objects with three private fields 65 times faster.
- Checked with the class tests of test262 (9,695 tests, the same results in five JIT modes including stress exits and
  deep inlining), the JIT test matrix (9,262 LibJS results, 0 mismatches) and two new JIT regression programs.

### Regular expressions: fewer detours
- `RegExp.prototype.flags` answers from the pattern's own flags when the RegExp and `RegExp.prototype` are unmodified,
  instead of calling eight getters. `match()`, `matchAll()`, `replace()` and `split()` read it on every call.
- The regular expression engine skips an alternative that cannot match the current character without making a
  backtrack state, as in `/[a-c]{2,4}|[d-f]{2,4}|…/`.
- JetStream 3 in the `js` shell, median: OfflineAssembler 4.65 s → 2.93 s (−37 %), UniPoker 2.20 s → 1.61 s (−27 %).
- Checked with 2,520 test262 tests of RegExp and the String methods that use it (the same results as before), the
  LibRegex tests and the LibJS tests.

### Promises: no heap allocation for the usual single `then()`
- A promise keeps its first pair of reactions (the fulfill and reject reaction `then()`, `await` and `Promise.all()`
  add together) inline instead of in two growing lists on the heap. Most promises get exactly one pair, so creating,
  settling and collecting them no longer allocates and frees memory outside the garbage collector, and the collector
  no longer counts that memory towards its next run.
- JetStream 3 in the `js` shell, median of three alternating runs: doxbee-promise 5.66 s → 4.05 s (−28 %),
  async-fs 4.43 s → 4.17 s (−6 %).
- Checked with 2,527 test262 tests of Promise, async functions, async generators and `for await` (the same results as
  before, with and without the JIT) and the JIT test matrix (9,262 LibJS results, 0 mismatches).

### Canvas: putImageData() three times faster for small images
- `putImageData()` copies the pixels of a small image (up to 32 KiB, such as 50 × 50 pixels) into a shared memory
  block that many images share, instead of creating, mapping and later unmapping shared memory of its own for every
  call. Each image gets its own bytes of the block, which is freed once no image in it is used any more, so the
  Compositor never sees pixels change under it.
- 12,000 calls of `putImageData()` on 50 × 50 canvases: 370 ms → 121 ms (−67 %). Pages that animate many small
  canvases this way, such as MotionMark "Images", still wait for `getImageData()`, which reads the pixels back from
  the Compositor.
- Checked with the 635 canvas and ImageData tests of LibWeb and a pixel comparison of canvases of many sizes, with
  and without a dirty rectangle, against the previous release: identical.

## 2026.48.185 – 2026-12-07

### Windows: renderers in an AppContainer of their own, network service confined on its own
- Page processes and the image decoder now also run in an AppContainer of their own, without capabilities, as
  Chromium's renderers do (lowbox token on top of the restricted token at low integrity). A test on a real Windows 11
  showed that the restricted token alone still let a renderer open TCP connections, also to the loopback interface;
  in the AppContainer a renderer reaches neither the network nor services of the machine. Each renderer gets its own
  package SID, so renderers cannot open each other's objects. The browser's own folders get read access for
  application packages; in Program Files they already have it.
- A renderer that does not run in its AppContainer refuses to start, like one without the restricted token or the job.
- Pipes between the processes: a process in an AppContainer may not create named pipes, so it now makes unnamed pipes,
  as `CreatePipe()` does, overlapped and duplex as before. The privilege check no longer asks the local security
  authority, which an AppContainer cannot reach.
- The network service starts with its own token at medium integrity at most, without privileges and administrator
  groups, inside a job that keeps it from starting processes and from the clipboard. It never falls back to an
  unconfined start.
- New test `TestWindowsSandbox` starts a probe confined exactly like a renderer and like the network service and checks
  from outside what it could still do: a renderer can neither read nor write the user's files, start processes, read
  the clipboard, write the user's registry nor connect to the network; the network service can reach the network but
  start no process. Both pass on Windows 11.

### Passkeys and Credential Management
- `navigator.credentials.get()` and `create()` follow the order of checks of Credential Management Level 1: an aborted
  signal rejects with its reason first, unknown or combined credential types with `NotSupportedError`, and a document of
  an opaque origin (a sandboxed frame, a `data:` URL) with `SecurityError`. The promise settles in a task, so an abort
  that comes after the call still wins.
- Passkey ceremonies can be canceled with `AbortSignal`: the passkey dialog or the security key prompt closes, and the
  promise rejects with the signal's reason.
- `PublicKeyCredential.getClientCapabilities()` lists its keys in lexicographic order; `parseCreationOptionsFromJSON()`
  and `parseRequestOptionsFromJSON()` fill in the defaults and convert the base64url values of the extensions
  (`credBlob`, `largeBlob.write`, `prf`).
- New `PublicKeyCredential.signalUnknownCredential()`, `signalAllAcceptedCredentials()` and
  `signalCurrentUserDetails()`: they check the base64url values (`TypeError`) and that the RP ID belongs to the page's
  site (`SecurityError`).
- `navigator.credentials.create()` makes `PasswordCredential` and `FederatedCredential` objects for the page, as their
  constructors do; nothing is stored. `store()` rejects with `NotSupportedError`, as WebAuthn says for public key
  credentials. Credential descriptors are converted before any other step, so a `SharedArrayBuffer` in
  `excludeCredentials` or `allowCredentials` always gives a `TypeError`.
- Web Platform Tests (webauthn, credential-management, navigation preload): 2318 of 2495 passed before, 2468 of 2573
  now.

### Autofill
- A click into a login or address field that already has the focus opens the suggestions again. Before, the check
  compared the field with the text node inside it and missed the click. The suggestions still only appear after a
  user action, not after a focus by script.

### Service worker navigation preload
- A navigation preload that is redirected now gives the service worker an opaque-redirect response, as the Fetch
  standard has it, instead of following the redirect itself.

### WebRTC
- New `RTCRtpSender.getCapabilities()` and `RTCRtpReceiver.getCapabilities()` for "audio" and "video": the codecs the
  browser can send and receive (Opus, VP8, VP9) and the header extensions (MID and RTP stream IDs). Codecs it cannot
  decode are left out, so a page never picks one of them.

### JavaScript
- `Date.parse()` understands the output of `Date.prototype.toString()` again when the time zone name in brackets holds
  letters beyond ASCII, as German names do ("Mitteleuropäische Normalzeit"). JetStream's validatorjs test failed on it
  and the whole JetStream run stopped there; it now runs to the end.
- Private class fields (`this.#x`) use an inline cache, like ordinary properties: about 20 % faster in a loop that reads
  and writes them. Compiled code still calls into the interpreter for them; that remains to do.

### Benchmarks
- New `Meta/browser-benchmarks.py` runs Speedometer 3.1, JetStream 3 and MotionMark 1.3.1 in Dumango Browser, Firefox
  and Brave on the same machine, each run with a fresh, empty profile that is deleted afterwards, several times, and
  writes median and spread per browser and suite for every release.

## 2026.48.184 – 2026-12-07

### Private window: the private session ends with the last private window
- Closing the last private window now ends the private session, as in Firefox, Chrome and Brave. Its recently closed
  tabs and windows go with it, so Ctrl+Shift+T in the next private window no longer brings back a page of the earlier
  private session, and its favicons, cookies, site data and permission choices are gone too.
- The downloads list of the private session is emptied at that moment. A private download that is still running
  finishes and then leaves the list; a paused one is canceled. The downloaded files stay where they were saved, as in
  other browsers. Starting a new private session from the menu still cancels running private downloads.
- "Häufig besucht" on the new tab page of a private window no longer shows the most visited sites of the normal
  history. The private window has no history of its own to count, so the tiles stay empty there.
- Allowing pop-ups for a site from the blocked pop-up menu of a private window now holds only for the private session
  ("Pop-ups für … in dieser privaten Sitzung erlauben"). Before, the host was written to the profile's settings for
  good and pop-ups were allowed in normal windows too. The browser's own pop-up check and the renderer both know of
  the private exceptions.
- Saved sign-ins and addresses: the new switch "In privaten Fenstern anbieten" in the password settings turns off
  offering them in private windows; it is on by default, as in Brave. Picking a saved sign-in or using a saved passkey
  in a private window no longer records the time it was used last in the profile. Private windows still fill nothing in
  by themselves and save no new sign-ins.
- Service workers now run in private windows too, as in Firefox, Chrome and Brave. Their registrations, Cache Storage
  and scripts live in the memory of the private session and end with it; nothing reaches the profile. Push
  subscriptions are not available in private windows: `pushManager.subscribe()` rejects with `NotAllowedError`, and a
  private page neither sees nor ends a subscription of the normal profile. The banking window keeps service workers
  off.
- Linux and Windows: shared code, works the same on both.

### Hang watchdog: the log notes when the window stops answering
- If the browser window does not answer for two seconds, the log (journal on Linux) notes how long, what the window
  was doing (for example loading a pinned tab or waiting for a page to be set up in the background) and, on Linux,
  how much the processor, the disk and memory held up all programs in the last ten seconds. When the window answers
  again, the log notes after how long. This tells a hang of the browser apart from a system that stalls as a whole.
- Checked with a test profile of 37 pinned tabs, the maximum memory saver and pages with 78 MB of Cache Storage each,
  under X11 and Wayland: selecting eight not yet loaded pinned tabs one after another, 0.4 and 1 second apart, kept
  the window busy for at most 0.45 seconds per tab.
- Linux and Windows: the watchdog runs on both; the system load figures exist on Linux only.

## 2026.48.183 – 2026-12-06

### Service workers: messages from pages arrive as ExtendableMessageEvent, clients are WindowClients
- A message a page posts to its service worker with `postMessage()` now arrives in the worker as an
  `ExtendableMessageEvent`, as the Service Workers standard asks: `event.source` is a `WindowClient` for the page that
  sent it (with its id, URL and frame type), `event.origin` is the page's origin, and `event.ports` is a frozen array of
  the transferred `MessagePort`s. The worker can answer that page directly with `event.source.postMessage()` and keep
  itself busy with `event.waitUntil()` until its answer is ready. Before, it got a plain `MessageEvent` without a
  source, so `event.source` was null and `waitUntil()` did not exist.
- The sender is the window or frame whose `ServiceWorker` object posts the message, as in other browsers, so a page
  that posts through the worker object of one of its frames gives the worker that frame as the source.
- Window clients are `WindowClient` objects now, also those of `clients.matchAll()` and `clients.get()`:
  `visibilityState`, `focused` and the frozen `ancestorOrigins` array tell the worker whether the page is visible, has
  the focus, and which origins embed it. `client.navigate(url)` loads another page in a window or frame the worker
  controls and resolves with its new `WindowClient`, or with null for a page of another origin; `about:blank`, an
  invalid address, a client the worker does not control or a navigation that fails rejects with a TypeError.
  `client.focus()` brings the window to the front, but only while the worker handles a click on one of the website's
  notifications, as the standard asks; otherwise it rejects with an InvalidAccessError, so no website can pull its tab
  to the front by itself.
- A message that cannot be deserialized in the worker, such as one holding a SharedArrayBuffer, which cannot be
  shared with the worker's agent cluster, fires `messageerror` with the same origin and source instead of being lost.
- Messages posted while the worker's script still runs are delivered once it has run, in order. A worker that does
  not finish the work it extended a message event with in five minutes is ended, as for other events.
- The message now goes to the worker on its own channel instead of the port the worker was started with, so every
  page of the website reaches the worker, not only the one that started it.
- `ExtendableMessageEvent` exists only in service workers. Messages from dedicated workers and other service workers
  still arrive with a null source.
- The service worker regression tests check the event type, origin, source, frame type, frozen ports, a reply through
  `event.source` and `waitUntil()`, the WindowClient attributes, a message from a frame, `focus()` without a click,
  and `navigate()` to the same origin, to another origin, to `about:blank` and to an invalid address.
- Linux and Windows: shared engine code, works the same on both.

### Bindings: a dictionary that fails to convert no longer corrupts the heap
- When a script passed an options object whose member could not be converted, such as
  `new ExtendableMessageEvent('x', { source: self })`, the generated conversion returned from inside the braced
  initializer of the dictionary. The members converted before it were then never destroyed, so the roots of a list of
  objects stayed registered with the heap while pointing into memory that was reused, and the renderer crashed when
  the worker or page went away. The binding generator now converts every member into a variable of its own before it
  builds the dictionary, which fixes this for every dictionary of the engine's C++ bindings.
- A regression test creates such an event fifty times in a service worker and checks that nothing crashes.

### Frames know which origins embed them
- A document in a frame got an empty list of its ancestor origins, because the list was made while the document had
  no navigable yet. It now takes the frame's container document from the navigable it is created for, so the list
  holds the origins of the pages that embed it, as the HTML standard describes. A service worker sees it as
  `WindowClient.ancestorOrigins`.

### README: shorter feature list
- The "New features" section of both READMEs is much shorter: one or two sentences per feature, related features
  merged, and the web platform features (service workers, storage, graphics) in a group of their own. The details
  stay in the changelog.

### README: installation for beginners
- The READMEs start with a short "Install" section: which file to download for Fedora, Ubuntu and Linux Mint, and
  Windows, how to install it with a double-click or one terminal command, what to click when Windows SmartScreen warns
  about the unsigned installer, and how updates and removal work. Building from source moved to its own section.
## 2026.48.182 – 2026-12-06

### Start with many pinned tabs: background loading only while memory allows
- After a start with many pinned tabs the mouse pointer could stutter for minutes. With 36 pinned tabs the browser had
  42 renderers and 13 GB in use two minutes after the start, because every pinned tab was loaded in the background,
  also when the system was already short of memory and swapping. The desktop's compositor then had to wait for memory
  and processor time. Before each background tab, the browser now asks the system how much memory is left (the same
  check the memory saver uses, `/proc/meminfo` on Linux, `GlobalMemoryStatusEx` on Windows): once memory runs short,
  no further tab loads before the user selects it, and the remaining tabs keep showing icon and title.
- With the memory saver at "Maximal", which unloads a hidden tab after 15 minutes anyway, pinned tabs now load only
  when selected, as Firefox restores tabs on demand. Tabs of the sites under "Immer aktiv lassen" still load in the
  background, for their messages and calls, as long as memory is not about to run out. The other levels load all
  pinned tabs in the background as before, two to four at a time, while memory allows.
- New test TestBackgroundTabLoader; the environment variable `DUMANGO_TEST_MEMORY_PRESSURE` (`normal`, `warning`,
  `critical`) lets tests simulate short memory for the loader. Plain Qt UI code, the same on Linux and Windows.

## 2026.48.181 – 2026-12-06

### Cookie banners are rejected automatically
- Settings → Content blocking → "Cookie-Banner automatisch ablehnen" (on by default) answers cookie banners with
  "reject all", also where that choice is only in the banner's settings: purposes are switched off one by one and the
  choice is saved. The banner is invisible while this happens.
- It follows the rules of Consent-O-Matic (Aarhus University, MIT License) for more than 200 consent platforms and
  sites, such as Cookiebot, OneTrust, Usercentrics, Didomi, Sourcepoint, Quantcast, TrustArc and consentmanager. Its
  engine and rules are part of the browser; nothing is downloaded. `Meta/import-consent-o-matic.py` takes newer rules.
  Dumango adds rules of its own in `Meta/cookie-banner-rules.json` for banners those rules miss: Usercentrics in its
  shadow tree (dm, Rewe and many more) and Hetzner.
- The engine only runs in a page or frame that holds what one of the rules looks for, which the browser checks a few
  times in the first seconds of a page. Other pages neither load nor keep the rules.
- Websites listed under "Ausgeschaltet auf" in the content blocking settings keep their banners.

## 2026.48.180 – 2026-12-06

### Printing with print preview
- Ctrl+P, Edit → "Drucken…" and `window.print()` open a German print preview. The page is laid out for print media:
  `@media print` rules and `matchMedia("print")` apply while it is laid out, `beforeprint` and `afterprint` are fired
  as the HTML standard's printing steps say, and the page's scripts are paused until the preview is closed.
- Pages are A4 or the default printer's paper, with margins; page breaks never cut a line of text or an image shorter
  than a page, and `break-before`/`break-after: page` start a new page.
- "Drucken …" opens the system's print dialog (CUPS on Linux, the Windows print dialog on Windows); "Als PDF speichern
  …" writes a PDF file. Headers and footers with title, date, address and page number can be turned off.
- In the PDF viewer, Ctrl+P and its own print button print the PDF's pages.
- A page that calls `print()` again right after each preview was closed is ignored after three times in a row until
  it waits ten seconds, so a print loop cannot lock the user out of the tab. Pages in background tabs cannot print.

## 2026.48.179 – 2026-12-06

### Clear data on exit
- Settings → Privacy → "Beim Beenden löschen" deletes, when the browser quits, the cookies and data of websites, the
  cache, the history and the list of downloads, each on its own switch. Single websites can always be deleted or always
  be kept, in a list there and in the site settings of each website; a website and its subdomains count together.
- If the browser crashed or was killed, the deletion runs at the next start, before any page loads.
- Open and pinned tabs, the session, bookmarks, passwords, HSTS and site permissions are never touched.

### Calculator, unit conversion and QR code
- The address field shows the result of a calculation (`12*7+3`, `2^10`, `sqrt(2)`, `5!`, `200 + 10%`, `sin(pi/2)`)
  or a unit conversion (`10 km in mi`, `70 °F in °C`, `3 l nach cups`, `1 GiB in MB`, `100 km/h in m/s`) at the top of
  its suggestions, with German number formatting. A click or "Kopieren" copies it. It is worked out on the device;
  dates and phone numbers are not taken for calculations.
- "QR-Code für diese Seite…" in the context menu of the address field and of the page shows a QR code of the address
  (ISO/IEC 18004, made on the device), which can be copied as an image or saved as PNG.

### PDF viewer in German
- The built-in PDF viewer (pdf.js) showed its texts in English. It now gets pdf.js's own German translation for every
  language. pdf.js reads its texts with XMLHttpRequest, which may not reach the browser's resource: URLs from the
  viewer's isolated origin, so the texts come with the viewer page as data: URLs; the isolation stays as it is.

### Password leak check
- Passwords and passkeys → Protection → "Datenlecks" checks, once the user turns it on, whether saved passwords appear
  in known data breaches, with the k-anonymity range API of Have I Been Pwned: only the first 5 characters of each
  password's SHA-1 hash are sent, with padded answers, and the comparison happens on the device. Found passwords are
  marked in the list and named in the card; results stay in memory only and are dropped when the check is turned off.

### Fixed
- The crash bar offered "Start fresh session" in English; it now reads "Neu starten".
- "Nie für diese Website" in the prompt to save a password was cut off; the prompt is now wide enough for its buttons.
- The pre-built tests of the update check still expected packages on Codeberg; they now use git.dumango.com.

## 2026.48.178 – 2026-12-06

### Location: a site that asks again gets an answer, and "Einstellungen öffnen" reaches GNOME's location page
- After the system refused the location once (location service off, or the service not answering), every further
  request of a page went unanswered for two minutes: Qt's GeoClue source kept the timer of the refused request
  running and ignored new requests until it ended. Sites with a short timeout, such as wetter.net with ten seconds,
  then reported "Standort konnte nicht ermittelt werden" instead of the real reason. The browser now starts a fresh
  location source after such an error, so the next request is answered at once (allowed, refused or the position).
- On Windows every location request went unanswered when Windows refused the location (location turned off, or
  "Nein" in Windows' own question): Qt's Windows source reports the refusal while the request is still being made,
  before the browser had noted it, so the answer was lost and pages only ended with their own timeout. Answers of the
  location source now always arrive after the request is noted; a refusal reaches the page at once and the card with
  "Einstellungen öffnen" (Windows: "Datenschutz und Sicherheit > Standort") appears, as on Linux.
- When the system's location service is off, the card under the icon at the left of the address bar offers
  "Einstellungen öffnen". On GNOME 46 and newer it opened nothing, because location is no longer a panel of its own
  there but a page of "Datenschutz und Sicherheit". The browser now asks GNOME Settings which panels it has and opens
  "Datenschutz und Sicherheit > Ort" directly (GNOME 47 and newer, such as Fedora 45 and Ubuntu 26.04; GNOME 46
  on Ubuntu 24.04 opens "Datenschutz", where "Ort" is the next click), or the old panel on older versions. Turning on
  "Automatische Geräteortung" there and reloading the page lets an allowed site get the location. KDE and Windows
  are unchanged.

## 2026.48.177 – 2026-12-06

### Service workers: crashes, storage limit, isolation, offline start and standard behaviour fixed
- A service worker that a dedicated worker registered could crash the tab when that worker ended, and again when the
  browser quit: the worker kept for its 10 seconds after a page left was not ended with the thread that owned it. It
  now ends with that thread.
- The 1 GB limit of the cache of a website did not hold for responses that arrive in chunks without a length, so
  `cache.addAll()` could fill the disk. Every response now counts with its real size, the browser refuses to store
  more than 2 GB of a website's data in the profile at all and keeps enough free disk space; `localStorage` and
  `sessionStorage` get their refusal only for themselves.
- A page that requires `Cross-Origin-Embedder-Policy: require-corp` could load a resource of another website without
  `Cross-Origin-Resource-Policy` through its service worker. The answer of the worker is now checked like one from the
  network and blocked.
- A service worker's script and the scripts it imports with `importScripts()` are now kept with the registration in
  the profile (up to 32 MB per worker), so a web app starts offline after a restart too. `update()` and the soft
  update now also compare the imported scripts, and a change to one of them installs the new worker.
- The running worker is now taken over when a page of its scope loads again or a link stays in the scope, instead of
  being started anew for every navigation: it keeps its state, and pages load faster.
- `self.registration.update()` and `self.registration.unregister()` work inside the worker.
- `client.postMessage()` of a worker reaches every window and frame, not only the one that started the worker, and the
  message event has the worker as `source` and the website as `origin`.
- A new worker now waits, as the standard says, while pages still use the old one, until they are closed or reloaded
  without it, unless it calls `skipWaiting()`.
- Opaque responses (fetched with `no-cors` from another website) stay in the cache after a restart. For the storage
  estimate they count with a random padding, as in other browsers, so a page cannot learn their size.
- `Cache` objects a page holds now see what the worker or another page put into the same cache.
- `navigator.storage.estimate()` counted cache data a third too high.
- A worker that never answers a request or hangs in an endless loop is ended after 120 seconds for a request and 300
  seconds for other events; the request then goes to the network, and the next one starts the worker anew.
- A service worker that one tab registered, updated or removed now also applies at once in the other tabs of the
  website that run in another process, without a reload.
- `Vary` of cached responses was compared the wrong way round, so a response for one user could match a request of
  another one.
- `navigator.serviceWorker.register()` with a plain address crashed the tab on pages that require Trusted Types, such
  as YouTube. Such a page now gets the TypeError the standard asks for.
- `importScripts()` inside a promise reaction of a worker's first run (as Squoosh does) made `register()` hang. It
  works again.
- A worker that used `clients.matchAll()` or `client.postMessage()` while its script first ran lost those calls; the
  messages now arrive.
- When the worker of another registration claimed the last page of a registration, a new worker of that registration
  waited for ever instead of taking over.
- A frame or page that was closed while the browser checked its worker for an update could block every later
  `register()`, `update()` and `unregister()` of that website until the tab was closed. The check now ends with it.
- `cache.add()` and `cache.addAll()` ignored the `AbortSignal` of a request: an aborted request was stored anyway, and
  a response whose body never ends kept them waiting for ever. They now reject with `AbortError` and store nothing.
- New regression tests for service workers in `Tests/ServiceWorker` (registration, fetch, cache, quota with chunked
  responses, COEP/CORP, offline start, a worker registered by a dedicated worker, hanging workers, several processes)
  run before every release.
- Not yet changed: a worker's response is still passed to the page as a whole, not as a stream, and the first opening
  of a very large cache (hundreds of MB) still takes the page about one to two seconds.

### Pinned tabs always come back, and a bar to restore the tabs after an unexpected exit
- Pinned tabs could be gone at the next start. When the last window closed but the browser kept running without a
  window, a later start handed over to that process, and the window it opened there took the place of the closed
  window: the next start restored only that new window, and the pinned tabs stayed behind as a closed window. The
  same happened to the pinned tabs of a window closed while another window stayed open. The pinned tabs of such a
  window now come back at the next start, at the front of the window that opens first (or in a window of their own),
  and a tab that is pinned there already with the same page is not added twice. Only closing or unpinning a pinned
  tab itself removes it. The stored session keeps its format; nothing is deleted.
- Once the last browser window is closed, the browser now ends on Linux and Windows, even when another window of its
  own, such as the task manager, is still open, so it never keeps running unseen.
- After the browser ended unexpectedly (a crash, a kill or a power loss), the pinned tabs come back by themselves and
  a colored bar above the page says "Dumango wurde unerwartet beendet." with the number of tabs that can be restored
  and the button "Tabs wiederherstellen", which brings back all other tabs and windows, as in Brave. This also holds
  with "Vorherige Fenster und Tabs wiederherstellen" switched on, so a page that brought the browser down does not do
  it again right away. After two unexpected exits in a row nothing comes back by itself, and the bar offers every tab,
  pinned ones included. The bar replaces the card that asked before; closing it leaves the tabs under "Zuletzt
  geschlossen". Works on Linux and Windows.

### Location: allowed sites get the location again, and a clear message when the system withholds it
- After every start on Linux, every website was told that location access was blocked, also a site the user had
  allowed it for ("Standortzugriff ist blockiert"). The Hub process set up the permission defaults before the
  location provider was connected, found none, and kept the location switched off globally until a restart that
  never fixed it. The defaults and every open tab are now updated as soon as the provider is connected, so an
  allowed site gets the location on the next reload. On Windows the provider is connected first, so this did not
  happen there.
- The D-Bus library shipped with the Linux packages looked for the system bus under a path of the build machine, so
  the browser never reached the system's location service (GeoClue), and the check of the system password through
  polkit could not reach it either. The UI and the Hub now use the system's own bus socket
  (`/run/dbus/system_bus_socket`), unless `DBUS_SYSTEM_BUS_ADDRESS` names another one.
- When a site is allowed but the system's location service is off or withholds the location from the browser, a card
  under the icon at the left of the address bar now says so once per site and tab, and "Einstellungen öffnen" opens
  the location page of the system settings (GNOME or KDE on Linux, "Datenschutz > Standort" on Windows), instead of
  only the page's own message that the browser blocked it.

### Site settings: all settings of a site in the site card instead of the whole settings window
- "Alle Einstellungen" in the site card (the icon at the left of the address bar) now opens a page of the card itself
  with every setting of the site: location, microphone, notifications and camera with "Fragen", "Erlauben" and
  "Blockieren", and JavaScript, cookies and pop-ups with the default or an exception, each with its colored symbol.
  Changes apply at once to the shown site; "Alle Websites verwalten" opens the settings page for all sites. Before,
  the button opened the whole settings window over the tab. The page gets the height it needs also on small screens.
- The buttons of the site card took no colors from the card's style; they now look like the other buttons there.
- The settings page for one site showed the camera twice, once as "Noch nicht unterstützt".

## 2026.48.176 – 2026-12-05

### Windows: starting again while the browser runs or starts, and a start window
- Starting the browser a second time on Windows, while it was running or still starting, crashed the new process
  (a failed check in the Hub's connection to the UI): it handed the request over and then crashed instead of ending.
  A click on the Start menu entry, the desktop icon or a link from another app while the browser was open did this.
  The launch now ends right after the handover, as on Linux.
- The first start after the computer starts can take more than a minute on Windows: Windows Defender checks each of
  the browser's libraries, which are not signed, and asks its cloud about every one of them. Windows only showed a
  busy cursor meanwhile. The Start menu, the desktop and the installer now start the browser through the new small
  program `DumangoBrowser.exe`, which only uses libraries of Windows itself: it shows at once a small window
  "Dumango Browser wird gestartet …" with a running bar, and goes away as soon as the browser shows its window or a
  running browser took over. Clicking again meanwhile only brings that window to the front. Links from other apps
  still go to `Ladybird.exe` directly.
- A helper that was just started now gets up to 150 seconds to answer for the first time, and a second launch waits
  as long for a browser that is still starting, instead of 30 seconds. Before, a slow first start could end the
  network process before it was ready ("Failed to connect to RequestServer"), and a second launch gave up silently.
- When the browser that is already running does not respond, a second launch on Windows now says so in a German
  message instead of ending without a word.

### Passwords: the list of saved sign-ins only when the user asks for it
- The list of saved sign-ins opened by itself as soon as a page had a sign-in form and focused one of its fields:
  in background tabs, in the tabs restored after a restart, and then over whatever other page was shown. Now it
  appears, as in Chrome and Brave, only when the user turns to the field: by clicking it, by moving into it with
  the keyboard, by pressing the down arrow in it, or when the page focuses it right after a click or key press of
  the user (transient activation). Autofocus and a script's focus() without the user do not open it. The same holds
  for saved addresses and for the offer of a strong password.
- The browser shows the list only for the tab that is shown, in the window the user is in, and only when the field
  lies within the visible page, so no page can open it over another tab or away from its own field. It closes on a
  tab or window switch, on scrolling with the wheel or with Page Up/Down, Home and End, and with Escape. The heading
  names the site, now also for addresses.
- Unchanged: the browser fills in the one sign-in saved for exactly a page's origin by itself, on HTTPS pages, into
  a visible password field of the top-level page only; frames, also of the same site, never get sign-ins. Plain
  LibWeb and Qt code, the same on Linux and Windows.

## 2026.48.175 – 2026-12-05

### Banking window on Windows
- The banking window now opens on Windows too: menu → "Banking-Fenster öffnen", the new Start menu entry "Dumango
  Browser Banking-Fenster", the question before a bank's site loads in a normal window, the hint bar and the green
  address field of bank sites work as on Linux. It keeps every rule it has on Linux: HTTPS only, no extensions, no
  third-party cookies, no cache, no history, no remote control, nothing kept after closing.
- Its pages run only in a fully confined renderer. The browser starts the banking window's renderers with the new
  option `--strict-sandbox`, which no other option can turn off: after the sandbox is set up, the renderer checks that
  it runs at low integrity, with the restricted token that cannot read the user's files, and inside the job without
  child processes, clipboard or other windows. Normal windows only warn where one of these is missing; a banking
  renderer that lacks one ends before it loads anything. On Linux and macOS the sandbox already refuses to start
  incomplete, so the check adds nothing there.
- On Windows the banking window has a taskbar group of its own (its own AppUserModelID), so that it is never grouped
  with, or taken for, a normal browser window.
- Tested on Linux (banking WebDriver test, LibWebView tests) and in a Windows 11 VM: banking window from the menu and
  from the Start menu, bank site question in a normal window, renderer with restricted token, low integrity and job.

### Windows installer: privacy page, ready for code signing
- The installer has a new page "Datenschutz" after the choice of the folder. It says which connections the browser makes
  by itself (update check with git.dumango.com and Codeberg, updates of the switched-on filter and protection lists,
  which are checked on the device only), that it sends no usage data, telemetry or history, that crash reports leave
  only with consent and sync goes only to a server the user sets up. A check box decides whether new profiles may make
  these automatic connections ("Automatische Verbindungen erlauben", on by default). The choice is stored for all users
  of the computer, only where administrators can change it; a profile that starts for the first time follows it, and
  Einstellungen → Datenschutz und Sicherheit → Automatische Verbindungen can change it at any time. An update keeps the
  earlier choice, and the silent update the browser runs asks nothing. Linux packages install without questions, as
  before.
- `Meta/package-windows.py --sign-command '<command with {file}>'` signs the browser's own programs before they go into
  the installer, and makensis then signs the uninstaller and the installer with the same command. Libraries of other
  projects (Qt, vcpkg, the compiler's runtime) are not signed with it. Without the option nothing changes.
- The installer is still unsigned, so Windows shows "Unbekannter Herausgeber". There is no free certificate in the
  browser's own name: the Microsoft Store, which signs for free, takes only browsers with the Chromium or Gecko engine,
  Azure Artifact Signing costs money and is not open to individuals in the EU, Certum's open source certificate costs
  from about 25 euros a year. Free code signing for open source projects comes from the SignPath Foundation and from
  OSSign, both under their own name as the publisher; their conditions (among them a verifiable build on a CI service
  they accept, and for SignPath signed builds of the upstream project) are being checked. Until then the `.sha256`
  checksum and the `.asc` signature next to the installer show that it is unchanged.

### Bookmarks: drag entries from the bookmark list onto the bookmarks bar
- Folders on the bookmarks bar and the » button open a searchable list instead of a menu, and its entries could not
  be dragged anywhere. Now a bookmark or folder from that list can be dragged with the mouse onto the bar: it goes
  wherever the insertion mark shows, or into a folder on the bar, which lights up and opens while the pointer rests
  on it, so the entry can also go to a chosen place inside the folder or one of its subfolders.
- The dragged entry follows the pointer as a translucent button on the bar. Escape cancels the drag, and letting go
  anywhere else, including over the list itself, changes nothing and opens nothing. A plain click on an entry still
  opens it, and Ctrl+click or the middle button still open it in a background tab.
- A folder cannot be dropped into itself or one of its own subfolders. Dragging and rearranging entries on the bar
  itself works as before. Plain Qt code, the same on Linux and Windows.


### Downloads: percent, speed and time left at a glance, smoother and lighter
- The list of downloads under the toolbar button now shows, for each running download, how far along it is in
  percent next to the file name, the speed at the end of the status line, and how much has arrived and how long it
  still takes, such as "13,2 von 60 MB · noch 31 Sek." and "1,5 MB/s". The tooltip of the line spells out all of it.
  The bar glides to each new amount instead of jumping.
- The tooltip of the downloads button tells percent, speed and time left of all running downloads together, such as
  "Wird heruntergeladen · 64 % · 2,1 MB/s · noch 8 Sekunden". The ring around the button fills as before.
- about:downloads shows the percentage next to the size, and its bars tell screen readers their name and how far
  along they are (role progressbar with value). Sizes and speeds are written the German way, with a decimal comma
  ("12,4 MB", "512 Bytes" instead of "12.4 MB", "512 bytes").
- Lighter: progress arrives about ten times a second, but the button, the list and about:downloads redraw at most
  four times a second; a download that starts, finishes, pauses or fails shows so at once. With "reduced motion" set
  in the system the bar and the ring jump instead of gliding. Same on Linux and Windows.


## 2026.48.174 – 2026-12-05

### Windows: an installer of its own, with updates and the renderer sandbox
- Dumango Browser now comes for Windows 10 and 11 (64-bit) as `dumango-browser-<version>-win64.exe` in the releases,
  next to the Linux RPM and .deb. The signed release list names the installer as the Windows package, so a Windows
  browser always updates with the installer and a Linux browser always with its RPM or .deb (covered by a new test).
- The update on Windows: the browser downloads the installer, checks its size and SHA-256 against the signed list,
  starts it after the User Account Control prompt, and comes back with all windows and tabs. The installer keeps the
  previous version aside and puts it back if the installation fails. The profile (bookmarks, passwords, history) lies
  in the user's AppData and is never touched by updates or by uninstalling; passwords, passkeys and cookies are
  encrypted there with DPAPI.
- The installer registers the browser for web links and HTML files, so that Einstellungen → Allgemein →
  "Standardbrowser" can make it the default browser: the button opens the Windows settings on the browser's page, as
  Windows lets no program change the default itself, and the status is read again when the user comes back.
- The renderer sandbox works on a real Windows now and was checked there: page and image processes run at low
  integrity with a restricted token that cannot read the user's files, one privilege, no child processes, and in a
  job without clipboard, global atoms or other windows' handles. Before, the page process died while loading
  (STATUS_DLL_INIT_FAILED): Windows wanted to start a console host for it, which the child process policy forbids. It
  now starts without a console.
- Fixed while testing on Windows 11: the browser hung at start-up because the Hub, which runs in the browser's own
  process on Windows, waited for an answer from itself; the network and graphics processes no longer open empty
  console windows; the helper programs and their libraries are installed next to the browser, where Windows looks for
  them; Windows' own file, socket and time functions replace POSIX calls that the Windows build lacked.
- Speed in a Windows 11 VM: the installer takes about 15 seconds, and later starts of the browser are ready in about a second. The first
  start after an installation or update takes longer, as Windows Defender checks the new files once.
- Not yet on Windows: the banking window (it follows now that the sandbox runs), crash reports, unlocking passwords
  with Windows Hello.

### Service workers: iframes, CORS headers, request bodies, claim(), Clients API, broken scripts
- Iframes and frames of a website are now controlled by its service worker, as in other browsers: their navigation goes
  through the worker's fetch event, and `navigator.serviceWorker.controller` names the worker. Before, the first
  document of a new iframe kept the creation URL about:blank of the document it replaced and was never controlled, and
  iframe navigations went straight to the network. Requests of embed and object elements still never reach a worker,
  as the standard asks.
- A CORS response from a worker now exposes the header names its `Access-Control-Expose-Headers` lists; before, the
  page could read none of them.
- Checked with the service worker tests of the web platform tests (251 test files on wpt.live, fresh test profile):
  passed subtests went from 1272 of 2731 (2026.48.171) to more than 18600 of about 19700, because the tests that need a
  controlled iframe now run at all. 20 large websites with service workers (Amazon, YouTube, WhatsApp Web, Element,
  Excalidraw, Squoosh, Spotify, Reddit, Zalando and others) load and navigate without a crash. Still missing: responses
  a worker streams without ending them (`respondWith()` with an open stream), the static routing API (`addRoutes`),
  and exact body sizes in resource timing for responses from a worker.
- Requests with a body (POST forms, `fetch()` and XHR with a body, PUT) now reach the worker's fetch event too; before,
  they skipped the worker and went straight to the network, so offline apps and background sync could not answer them.
  Bodies the page streams still go to the network.
- The first document of an iframe and of a reused window now gets the creation URL of its own address. Before, it kept
  about:blank, so the frame was not controlled and `navigator.serviceWorker.register()` from it failed with a
  SecurityError.
- `clients.claim()` now takes over the pages of the worker's scope and fires `controllerchange` there; before, it
  resolved and did nothing. A worker that activates after `skipWaiting()` takes over the pages of the old worker as
  well.
- `clients.matchAll()` (with `includeUncontrolled`) and `clients.get()` find all windows and frames of the website in
  the same storage partition, with their URL and frame type; before, they knew only the page that started the worker.
  `postMessage()` to another client and `clients.openWindow()` are still missing.
- `register()` and `update()` now wait until the worker script has run once: a script with a syntax error, one that
  throws while it starts or one with a broken import is rejected with a TypeError and the registration is removed,
  instead of being installed as a broken worker.
- A worker script that cannot be loaded (404, network error) is now rejected with a TypeError as the standard asks, not
  with a SecurityError; a wrong MIME type and a redirect are still a SecurityError.
- The worker script is loaded only once per registration or update; the worker takes the script the update fetched
  instead of requesting it a second time, so it always runs exactly the script that was checked.
- The registration object a page gets from `register()` now always shows the state the worker had when the promise was
  resolved; before, a fast worker could show up as active while its state still said installing. As in other browsers,
  it also gets the `updatefound` event of the first installation.
- Web platform tests (wpt.live, fresh test profile, 35 test files around these points): for example
  registration-script 2/10 → 10/10, update 30/35 → 54/55, ready 4/11 → 35/35, fetch-request-fallback 2/32 → 32/32,
  fetch-request-xhr 3/13 → 13/13, claim-affect-other-registration 0/1 → 10/10, controller-on-load 0/2 → 5/5. No test
  got worse. Still missing: `MessageEvent.source` and `ExtendableMessageEvent` for messages between page and worker.
- Linux and Windows: shared engine code, works the same on both.

## 2026.48.173 – 2026-12-05

### Service workers: redirects no longer crash the page
- Amazon (for example the account page or the order history) crashed the tab every time. The site's service worker
  lets navigations go to the network as a navigation preload, and the server answered with a redirect, for example to
  the sign-in page. A redirect that came from a service worker or a navigation preload skipped the redirect handling
  of HTTP fetch, so the navigation had nothing to follow it with and the renderer stopped on an assertion.
- Responses from a service worker and from a navigation preload now go through the same redirect handling as responses
  from the network: navigations follow the redirect, other requests get it as the redirect mode asks. A worker that
  passes a navigation on with `fetch(event.request)` gets its redirect followed too, as in other browsers.
- Should a navigation still get a redirect it cannot follow, it ends with an error page instead of crashing the tab.
- Navigation preload after a redirect: the preload asked for the page with the whole URL list of the navigation, so a
  worker that answered with `event.preloadResponse` gave a redirected response to a request whose redirect mode is
  "manual", and the browser showed an error page (on Amazon the "no secure connection" page instead of the sign-in
  page). The preload now asks only for the current URL, as the worker's fetch event does.
- Linux and Windows: the change is in the shared engine code and works the same on both.

### Error and crash pages redesigned
- Network error page: a centered card with a softly tinted round symbol, a heading that says what happened and a short
  list "Was du tun kannst". Each kind of error has its own symbol, color and tips: address not found (globe), DNS filter
  and blocked request (shield), server not answering or connection refused (plug), timeout (hourglass), no secure
  connection (open lock), page not found (page with question mark), no access (lock), server error (server). Light and
  dark, German, works without JavaScript; "Zurück" appears when there is a page to go back to.
- HTTP errors without a page of their own (404, 403, 500 and so on) are now explained in German by status; the status
  ("HTTP 404 Not Found") is shown under "Details anzeigen" next to the address.
- Tab crash and out-of-memory screen: a card in the window's colors with a round symbol (a torn page in coral, or a
  memory chip in amber for the memory limit). The crash report's buttons now look like the browser's other buttons:
  "Auf Codeberg melden" in blue, the others on a soft surface.
- The DNS hints on the error page and the HTTPS-only warning pointed to "Einstellungen → Netzwerk → DNS"; the setting is
  under "Erweitert". Fixed.
- Tests: the HTTP error test and the redirect error-page test follow the new texts.
- Linux and Windows: the pages are HTML and Qt drawing only, nothing platform-specific.

### Identity checks with Persona (OpenAI, others) no longer stay blank
- A `Content-Security-Policy` field that carries several policies separated by commas (as the CSP standard allows and
  as servers and CDNs produce when they join two fields) was read as one single policy. The second policy's nonce then
  landed in the first policy's `style-src-elem`, which by the standard switches off `'unsafe-inline'`, so every inline
  stylesheet was blocked. Pages built with styled-components stopped with an error and stayed white, for example the
  Persona identity check that OpenAI uses under `auth.openai.com/advanced-account-security/daybreak/identity`.
  `Content-Security-Policy` and `Content-Security-Policy-Report-Only` are now split into one policy per comma, as in
  Chrome and Firefox; each policy is enforced on its own, so nothing gets more permissive than the site asked for.
- Tests: unit test for splitting the fields in LibHTTP and a LibWeb test with two policies in one field.
- Linux and Windows: the change is in the platform independent header parsing.

## 2026.48.172 – 2026-12-05

### Security and resource audit: nine findings fixed
- Windows: page processes could read the user's files, because the restricted token still carried the user's groups
  for reading. Renderers now get a token whose restricting SIDs are only Everyone, Users, RESTRICTED and a SID unique to
  the renderer, so they read only folders opened for restricted processes. The browser opens its program and resource
  folders for them when it starts a renderer; objects the renderer creates (and its own token) stay accessible to it
  through the unique SID. If the folders cannot be opened, the renderer starts with the previous token and the browser
  logs this. Not yet tested on a real Windows.
- Extensions, activeTab: the permission applied to whichever tab was active, without the user invoking the extension.
  Now only a click on the extension's button or its popup grants the tab, until the tab shows another website or is
  closed.
- Extensions, frames: host permission for a tab's page also reached embedded pages of other websites
  (`allFrames`, `frameId`). Scripts now run only in frames the extension may access; the renderer checks again that each
  frame still shows the permitted origin. A `frameId` without permission fails with an error.
- RequestServer: an empty or odd `X-Content-Type-Options` field could crash the process. Fixed, with tests.
- Opaque response blocking: every 3xx response passed unchecked. Redirects with `Location` now reach the renderer
  without their body; other 3xx responses are checked like any response. A response to `OPTIONS` that kept its header
  fields no longer passes `Set-Cookie` to the renderer.
- Dialogs: `alert`, `confirm` and `prompt` from an embedded page of another website showed the tab's website as
  sender. They now say "Eingebettete Seite von <host>".
- Cache: large cached responses were read into memory at once and synchronously. They are now streamed in 256 KiB
  pieces as the renderer takes them.
- Canvas: many small `getImageData` calls each needed a round trip to the compositor. After a few of them the canvas is
  read once (up to 16 MiB) and later calls are served from that copy until the canvas changes.
- Tests: new tests for redirects and odd `X-Content-Type-Options` fields in opaque response blocking and for extension
  frame permissions and activeTab; the LibWeb test of all window properties now lists the OPFS interfaces.
- Linux and Windows: all fixes are portable; the Windows token change has not been compiled or tested on Windows yet.

## 2026.48.171 – 2026-12-04

### New home: git.dumango.com
- The repository now lives on git.dumango.com, a Forgejo instance of the project. Codeberg stays a mirror, keeps a copy
  of every release and remains the issue tracker, because everyone can open an account there.
- Update check: the signed version list is fetched from git.dumango.com first; if an address does not answer, the
  check tries the other addresses on git.dumango.com and then those on Codeberg. Packages are accepted from the releases
  on either forge, still only with the size and SHA-256 named in the signed list.
- The feed names every package twice, first on git.dumango.com and then on Codeberg, so browsers up to 2026.48.170,
  which take packages only from Codeberg, update as before.
- Links to source code, license, homepage, AppStream metadata, the default bookmark and the release page point to
  git.dumango.com. Bug, crash and compatibility reports still open an issue on Codeberg.
- `Meta/prune_codeberg_releases.py --forge dumango` prunes old releases on git.dumango.com like on Codeberg.

## 2026.48.170 – 2026-12-04

### Origin Private File System (OPFS)
- Sites such as venice.ai reported "Dein Browser unterstützt OPFS nicht": `navigator.storage.getDirectory()` did not
  exist. The browser now implements the origin private file system of the WHATWG File System Standard:
  `FileSystemDirectoryHandle` (`getFileHandle`, `getDirectoryHandle`, `removeEntry`, `resolve`, `entries()`, `keys()`,
  `values()` and `for await`), `FileSystemFileHandle` (`getFile`, `createWritable`, `createSyncAccessHandle` in dedicated
  workers with the modes readwrite, read-only and readwrite-unsafe), `FileSystemHandle` (`kind`, `name`, `isSameEntry`,
  `move`, `remove`), the writable file stream with `write`, `seek` and `truncate` that is a real `WritableStream`
  (`pipeTo()`, `getWriter()`), and `FileSystemSyncAccessHandle` (`read`, `write`, `truncate`, `getSize`, `flush`,
  `close`). Handles can be sent to workers with `postMessage` and stored in IndexedDB.
- Security: the files are kept by the browser process, never by the renderer. Every request names only the asking
  document or worker; the browser process derives the storage key itself, so a compromised renderer reaches no other
  site's files. Storage is partitioned like the rest of web storage (an embedded site gets its own file system per
  top-level site), opaque origins get a SecurityError, and only secure contexts see the API. Names are checked in both
  processes ('/' and '\\' are refused on every platform alike), requests from the renderer are parsed with bounds
  checks, and contents are stored under numbers, so no site-chosen name ever reaches the disk.
- Writable streams write to a working copy; closing replaces the file in one step, aborting or a failed write drops
  the copy. Locks follow the standard: an exclusive writable or a readwrite access handle blocks the others, and a
  file or directory with an open lock cannot be moved or removed. What a process or worker holds is released when it
  ends. A page that used such locks (itself or in a dedicated worker) is not kept in the back/forward cache, so a
  reload or the next visit can take the lock again.
- Quota: 10 GB per site together with its other web storage (512 MB in memory for private windows), shown by
  `navigator.storage.estimate()`. The file systems appear in "Website-Daten verwalten", are removed with the site's
  data and by "Browserdaten löschen", and private windows and the banking window keep them in memory only. Profile
  data: a new directory `FileSystem` beside the other databases; nothing existing is changed.
- Tests: new LibWeb tests for the window and for a dedicated worker; web-platform-tests of `fs/` on wpt.live pass
  1466 of 1525 subtests (open: the tentative `mode` property of writable streams, lock races while a move is still
  running, the missing `FileSystemWritableFileStream` global interface object). Checked on venice.ai with a separate
  test profile: the API is present, files are written, read, listed and removed, and the warning does not appear.
- Linux and Windows: the store uses the portable file and directory functions of LibCore and LibFileSystem; Windows is
  not tested on a real machine yet.

## 2026.48.169 – 2026-12-04

### Start with many pinned tabs: no more brief hang
- With many pinned tabs (tested with 36, favicons, 15,000 history entries, a 200 MB cookie and storage database and
  the uBlock/EasyList filter lists), the window could freeze for up to a second shortly after it appeared, mostly on a
  busy computer (measured with 64 background jobs: 0.54 to 0.99 s with 2026.48.167, 0.07 to 0.32 s now, by sampling the
  UI's main thread during the start).
- Restoring a tab no longer waits for the Hub: the UI hands the tab's history over and goes on, and the Hub loads the
  tab's address itself if the history cannot be restored. Before, the UI waited while the Hub started the tab's
  renderer and network processes.
- Every widget event went through a window filter that, for every button, asked the window system where the pointer
  is, a round trip to the X server. Building one tab sends hundreds of such events. The filter now asks only for
  pointer events.
- Each tab built its dialog for `alert()`, `confirm()` and `prompt()` with a native window of its own as soon as it
  loaded; it is now built the first time a page asks for a dialog.
- Background tabs start one after another, 120 ms apart, instead of two to four at the same moment, so the window
  answers clicks and keys in between.
- Favicons are encoded to PNG on a worker thread instead of the UI thread, where every restored tab encoded its icon.
- The spelling dictionaries (German, English and the system languages, about 0.2 s) are read on a worker thread after
  the start instead of before the Hub starts; spell checks asked for meanwhile wait for them.
- Removing favicons that nothing uses any more went through the whole history before the window showed; it now runs
  two minutes after the start.
- The same code on Linux and Windows (the Enchant spell checker and the X11 round trip are Linux only).

## 2026.48.168 – 2026-12-04

### File upload no longer crashes the page
- Choosing several files in a file picker (for example attachments in a webmail) crashed the page's renderer. The
  label next to the button, "3 Dateien ausgewählt", was built with a UTF-16 formatter that copied the German format
  text byte by byte and stopped at the "ä", which is not ASCII. The formatter now converts the literal parts of a
  format string as whole UTF-8 runs, so every UTF-16 text with umlauts, dashes or emoji in its format string works;
  the file button label was the only such place, and it is fixed at the root rather than at the call site.
- New tests: `TestFormat` formats UTF-16 strings with umlauts, emoji, escaped braces and a `C:\fakepath\` value, and
  the web test `input-file-non-ascii-names` chooses files named with umlauts, a dash and an emoji in a single and a
  multiple file input and checks names, `value` and that the page survives. Platform-independent code, the same on
  Linux and Windows.

## 2026.48.167 – 2026-12-04

### Website dialogs (alert, confirm, prompt) in the browser's own modern style
- `alert()`, `confirm()` and `prompt()` showed the site as "caldav.example.com says" and used the platform's standard
  buttons, which some desktops (KDE) draw with system icons and underlined mnemonics ("&Abbrechen"). The dialog now
  looks like the browser's permission prompts: the site's icon in a softly tinted circle, the site in bold followed by
  "meldet", and below it "Nachricht der Website, nicht von Dumango Browser", so that a page cannot pass its text off as
  the browser's. Plain "Abbrechen" and "OK" buttons without icons, OK in the accent color, with hover, pressed and a
  visible keyboard focus ring; the prompt field has a frame that turns the accent color while typing.
- Origin display against spoofing: the host as the address bar has it (Punycode for look-alike letters), with the port
  if the site names one; a host too long for the dialog is cut at its start, so that the end that names the site is
  always shown (the full host is in the tooltip and the accessible name). Local files show as "Lokale Datei", other
  pages without an origin as "Eine data:-Seite" and so on, instead of "file:// says".
- The question before leaving a page with unsaved changes had English buttons "Leave" and "Stay"; they are now
  "Verlassen" and "Bleiben", and that dialog, being the browser's own question, does not say that the site wrote it.
- Keyboard as before: Return confirms, Escape cancels, arrow keys and Tab move between the buttons, the focus stays in
  the dialog. Pure style sheet and layout change in the Qt UI, no extra timers or animations; the same code on Linux and
  Windows.

### Welcome page: the note that no other browser was found is readable again
- Without another browser on the device, as on a fresh Ubuntu whose Firefox was never started, the welcome page and the
  import dialog in the settings showed the note "Auf diesem Gerät wurde kein anderer Browser gefunden …" squeezed into
  one narrow column of the browser grid, broken after every second word. The note now spans the whole row.

### Update helper: no debconf noise on Ubuntu, Mint and Debian
- The helper that installs a browser update as root ran apt without a terminal, so debconf printed six lines about
  falling back from one front end to the next into the error output of every update. That output is what the browser
  reads to tell a locked package manager from a failed installation. The helper now sets
  `DEBIAN_FRONTEND=noninteractive`; apt asks nothing and the error output holds only real errors.
- Tested in an Ubuntu 26.10 VM: update 2026.48.165 to 2026.48.166 through the helper with the signed release list,
  empty error output; a changed release list, a wrong SHA-256 and a symlink instead of the package are still refused.

## 2026.48.166 – 2026-12-04

### Canvas drawings from the first seconds after the start no longer get lost
- A 2D canvas sends what it draws to its context in the Compositor. While a page had no connection to a Compositor yet,
  every command was dropped: the canvas stayed empty, or showed only what was drawn later, until the page drew it
  again. That happened in the first one to three seconds after starting with a new profile, or after the system's
  graphics facts changed, as the browser then starts the Compositor only once it knows how to paint, and whenever the
  Compositor is restarted. Pages that draw once at load time, such as charts, maps, captchas and games, stayed blank.
- A canvas without a Compositor now draws into a journal of its own: the records, with the fonts, images and video
  frames they name, as they would have reached the Compositor. As soon as the page has a Compositor, the canvas gets its
  context there, the journal is replayed into it in the usual batches, and the canvas shows in the same update. A
  canvas that waits in this way does not count as lost when the Compositor comes up, so it fires no `contextlost`.
- Bounded so that a page drawing in a loop cannot use up memory while it waits: at most 16 MiB per canvas and 64 MiB per
  page process or worker, records and image pixels counted; beyond that the canvas starts empty in the Compositor, as
  before. Nothing changes once the Compositor is connected, so drawing is as fast as before. Same code on Linux and
  Windows.
- `getImageData()` before the Compositor is up still reads transparent pixels, as before; afterwards it reads what was
  drawn.
- New test test-webdriver-canvas-before-compositor (fresh profile, rectangle, text and an animation frame drawn at
  load): fails with 2026.48.162, passes now.

## 2026.48.165 – 2026-12-04

### Security audit: TLS, certificates, HSTS, updates, cookies, telemetry, DNS, sandbox
- Audited: certificate checks (chain, host name only from subject alternative names, stapled OCSP answers, Certificate
  Transparency with two distinct logs), TLS 1.2 as the lowest version, HSTS with includeSubDomains and the preload
  list, the signed update feed (Ed25519, expiry, serial against rollback, SHA-256 and size of the package, root helper
  that checks its own copy), cookies (SameSite=Lax by default, third-party cookies partitioned by top-level site),
  connections the browser makes on its own (no telemetry; crash reports only when the user opens them as a Codeberg
  issue), DNS over HTTPS and TLS, and the process sandboxes on Linux and Windows. The points below were real gaps and
  are fixed; everything else was in order.
- Windows: secure WebSockets (`wss:`), DNS over HTTPS and early connections did not use the system's certificate
  authorities, as OpenSSL on Windows has none of its own, so their certificates could never be verified and they
  failed. Every connection of the network process now trusts the system store on Windows, as page loads already did.
- Windows: the image decoder, which parses the images of every website, ran without any confinement. It now starts
  like a renderer, with a restricted token at low integrity, inside a job and with exploit mitigations, and checks
  that before it decodes anything. On Linux it already ran under seccomp and Landlock. Not yet tested on a real Windows.
- A host reached with a certificate the user trusted by hand (only possible in the local network) could become a
  Known HSTS Host by its `Strict-Transport-Security` header. RFC 6797 forbids that for connections with certificate
  errors; such responses no longer set HSTS.
- Linux updates: the root helper behind pkexec trusted the SHA-256 that its caller passed. Any program running as the
  user could have started it with a package of its own named dumango-browser and shown the system's password prompt,
  whose text says the package was checked against the signed release list. The browser now puts the signed release
  list and its signature beside the downloaded package, and the helper checks them itself: the Ed25519 signature with
  the release key (with the `openssl` command, which the RPM and DEB now require), that the list has not expired, and
  that it names the SHA-256 of the copy it installs. rpm -U and apt-get -y still refuse older versions. Tested with a
  throwaway key: a good list installs; a changed list, a wrong or missing signature, an expired list, a package the
  list does not name and a symbolic link are all refused before anything is installed.
- Content Security Policy: the navigation of a `<frame>` element (in a `<frameset>`) was sent as an "object" request,
  so CSP checked it against `object-src` instead of `frame-src` and `child-src`. A page with `frame-src 'none'` could
  still load any frame of its own origin that way, and one with `default-src 'none'; frame-src 'self'` could load none.
  Frame elements now make "frame" requests, as the HTML standard says and as in Chrome and Firefox; content blocking,
  `Sec-Fetch-Dest` and site isolation treat them like iframes. New test: frame-src-governs-frame-elements.
- Content Security Policy: the web app manifest that the browser offers to install as an app is fetched by the browser
  process, outside of the page, so `manifest-src` was never checked. A manifest link that the page's policy does not
  allow (also through `default-src`) is no longer offered for installation.
- browseraudit.com with a fresh test profile: 0 critical, 389 passed before and 396 passed after these fixes (all eight
  frame tests now pass; one timing-dependent test failed in the second run instead). The 35 remaining warnings were checked one by one and are no security gaps: HTTPS-Only and the HSTS
  preload list turn the test's plain-HTTP requests into HTTPS (3 HSTS tests), `Content-Length` is a CORS-safelisted
  response header since 2019 and the server sends no `Content-Type` (4 CORS tests), the Referer sent was right in
  every case and only the same image URL was reused from the page's image list instead of being requested again
  (6 referrer tests), CSP 3 lets `'self'` match `wss:` of the same host (2 WebSocket tests), the Reporting API is not
  implemented (1), manifests are fetched only on installation (4), and the rest are tests that ask the server whether a
  request arrived the moment the frame's load event fires or 300 ms later, before a worker process has started or a
  script-started navigation reached the server (workers, form-action, frame-ancestors, sandbox, eval).
- The HSTS preload list (from Chromium) was downloaded once per build directory and then kept for good, so released
  builds aged with it. A cached list older than two weeks is now fetched again whenever CMake runs; if that fails, the
  build keeps the copy it has.

## 2026.48.164 – 2026-12-04

### Faster canvases that a page reads back often
- A 2D canvas draws on the GPU. Every `getImageData()` on it made the Compositor wait until the GPU had finished
  drawing, which stalled pages that read their canvases every frame, such as image filters, games, drawing apps and
  the "Images" test of MotionMark (getImageData and putImageData on many small canvases each frame): about two thirds
  of the page's time went into waiting for the GPU. Like Chrome and Firefox, a canvas without `willReadFrequently` that
  is read back for the third time now goes on drawing in memory, as if `willReadFrequently` were set; its pixels and
  transform come along, and a canvas with saved states or a clip moves at its next readback without them. It is still
  shown through the GPU. Canvases that are never or rarely read stay on the GPU. Same code on Linux and Windows.
- Measured with a MotionMark-like page (50 canvases of 50 × 50 pixels, read, changed and written back every frame, fresh
  test profile): 17–19 instead of 24 ms per frame, the script part 0.35 instead of 0.48 ms per canvas; on a busy GPU
  the difference is larger, since the wait grows with what the GPU still has to draw.
- Speedometer 3.1 and the other MotionMark tests were profiled too. Their time spreads over the JavaScript engine, the
  DOM, `innerHTML` parsing, style and layout, without a single spot where a change would pay off without risk; nothing
  was changed there. Details in Documentation/Performance.md.
- Known and not changed here: a canvas that draws before its page process is connected to the Compositor (in the first
  moments after a new process starts, before the Compositor is ready) loses what it drew until it draws again.
- Tested: new test test-webdriver-canvas-readback (a canvas read back often draws exactly like one that draws in memory
  from the start, with transform, clip and putImageData), the whole test-web suite.

## 2026.48.163 – 2026-12-04

### Settings: a section for downloads
- The settings have a section "Downloads" of their own (purple folder symbol, under Grundlagen), modeled on Brave: the
  folder downloads go to, shown with its full path and "(Standard)" while it is the system's downloads folder, with
  "Ändern…" and "Zurücksetzen", and the switch "Vor dem Download fragen, wo gespeichert werden soll".
- The folder only comes from the browser's own folder dialog: the settings page asks the browser process to open it and
  never sends a path itself, so no page, not even a compromised settings renderer, can point downloads somewhere else.
  The browser process checks the picked folder before it keeps it: it must exist, take a test file (rights, read-only
  drives and network shares all count) and lie outside the folders that configure or start programs (on Linux
  `~/.config` with autostart and user services, `~/.local` with application launchers and programs on the search path,
  `~/.cache`, `~/.ssh`, `~/.gnupg` and the browser's profile; on Windows `%APPDATA%` with the startup folder and
  `%LOCALAPPDATA%`), also when a symbolic link leads there. A refused folder shows the reason in German beside it.
- Before each download the folder is checked again; if it is gone, for example an unplugged USB drive, downloads land
  in the system's downloads folder and the settings say so, until the folder is back. The folder is stored per device
  in `Settings.json` (`downloads.directory`, empty for the system's folder) and is never synchronized.
- With "Vor dem Download fragen" on, every download (from a page, "Link speichern" and images) starts at once beside the
  downloads folder and opens the save dialog in the chosen folder; the file moves to the place picked there once it is
  complete, also onto another drive, and canceling the dialog cancels the download. "Speichern unter…" and screenshots
  open their dialog in the chosen folder too.
- Windows: a finished download now also moves to a folder on another drive (`MOVEFILE_COPY_ALLOWED` without
  replacing). The folder check resolves links through the opened handle there; the Windows build is only compile-checked
  for this, not tested on a real Windows.
- Existing profiles keep downloading into the system's folder: the new settings key is additive, with defaults.
- Tested: unit tests of the folder check (folder of the user, missing folder, relative path, file instead of folder,
  invalid UTF-8, protected folder, protected folder behind a symbolic link, folder without write access) and of the
  stored settings, and a download test that waits for the chosen place and lands there.

## 2026.48.162 – 2026-12-03

### Security: responses of other sites stay in the network process (opaque response blocking)
- CORS and Cross-Origin-Resource-Policy were checked only in the page process, after RequestServer had handed it the
  whole response. A compromised renderer could read protected responses of other sites that way, such as JSON with
  account data or the HTML of a signed-in page. RequestServer now applies opaque response blocking (ORB, the Fetch
  standard's successor of CORB, as in Chrome and Firefox) to every response from a site the page process does not host:
  it reaches the process only if CORS lets that origin read it (`Access-Control-Allow-Origin` with the requesting
  origin, which must be one the process hosts, or `*` without credentials), or if ORB allows it to be embedded. Scripts,
  style sheets and SVG pass by their type, images, audio and video by their first bytes. HTML, JSON, XML, PDF, Office
  files, archives, CSV, data behind a JSON security prefix, and responses with `Cross-Origin-Resource-Policy:
  same-site` or `same-origin`, reach the process as an empty response, as in Chrome: the body never leaves the network
  process, and of the header fields only `Content-Type`, `X-Content-Type-Options` and `Cross-Origin-Resource-Policy`
  stay, so a page sees the same failed image, script or style sheet, and `fetch()` with `mode: "no-cors"` the same
  opaque response, as before. As in Chrome, scripts are not parsed in the network process; a script served with a wrong
  type keeps working. Later ranges of a video or audio file pass once its first range sniffed as media.
- A response whose type does not settle it is decided on its first 1024 bytes, as the standard has it, or on its first
  16 when these settle it already (an image or media signature, `nosniff`, a status that is not ok), so a server that
  sends the rest of a body later does not hold up an image or a blocked script. A CORS preflight (OPTIONS) gets its
  header fields at once, which the page process checks, but not its body.
- Navigations to another site, which the navigating page process requests and the process of the target page adopts,
  give the navigating process the header fields and the first 1445 bytes it sniffs, no more; the rest goes only to a
  process that hosts the target site (or once the navigating process is bound to it).
- Responses from the disk cache are protected in the same way: a cached response that may not reach the process is
  read from the cache file instead of being handed over as a file.
- Extension pages, which reach the hosts they have permission for without CORS, and the browser's own process are not
  affected. Works the same on Linux, macOS and Windows; the new tests of the network process run on Linux and macOS.
- Tested: 9 unit tests of the ORB rules and 2 tests of the network process with a bound client (JSON blocked, image
  allowed, CORS for a hosted and a claimed foreign origin, CORP, navigation held until adopted), and the whole test-web
  suite (20480 tests, every one passing), whose test pages are file: documents, so every HTTP response there goes
  through ORB, including the Web Platform Tests for CORP, link style errors, prefetch and Cache Storage. 24 large sites
  (Wikipedia, heise, tagesschau, Spiegel, GitHub, MDN, BBC, YouTube, Amazon, eBay, Reddit, NYT, OTTO, OpenStreetMap
  and others) load with the same images and styles as with 2026.48.160; heise.de now and then misses its styles in
  both versions, from HTTP/2 stream resets (see below).

### Security: browser update through PackageKit no longer reads the package from the user's directory
- Since 2026.48.155 pkexec installs only a copy that root owns and that is checked against the SHA-256 of the signed
  release list, but on Ubuntu, Linux Mint and Debian the .deb went to PackageKit as a path in the user's directory.
  PackageKit up to 1.4 reads such a path only after the password prompt, so other software running as the user could
  swap the package in between and have it installed as root. The .deb is now installed by the same root-owned helper
  behind pkexec as the RPM, which the .deb recommends. PackageKit serves only where pkexec is missing, and only if its
  `InstallFiles` takes file descriptors (as PackageKit after 1.4 does): it then gets a sealed in-memory copy of the
  package (memfd with `F_SEAL_WRITE`), whose SHA-256 is checked after sealing, so no one can change it any more. A
  PackageKit that takes only paths is not used; the message names `sudo apt install pkexec` instead.
- Checked in Ubuntu 26.04 with PackageKit 1.3.4 and polkit: its `InstallFiles` takes paths only and rejects a sealed
  memory file by path, so the browser now uses pkexec there. Windows does not install updates itself yet.

### Service workers: replies through the Clients API arrive, navigations request the page once
- `client.postMessage()` from a service worker could reach a document nobody sees: the worker kept running for the
  page that started it, also after that page went into the back/forward cache, so its replies went there and the page
  in front waited forever (test-webdriver-service-worker timed out). The next live page of the site now takes the
  worker over, and the old one finishes its work within its grace period.
- A worker that answers a navigation from its cache and refreshes the cache from the network at the same time (cache
  first, as many sites do) made the browser request the page twice when the cached answer was marked `no-store`: once
  through the worker's refresh and once by the browser for a fresh copy. The browser now takes the response of the
  worker's own fetch of the page, and the server sees one request; without a network the worker's cached answer serves
  as before.
- `fetch()` of a service worker sets the request's service-workers mode to "none", as the Fetch standard has it.

### Fixes
- heise.de still came up without styling now and then (with 2026.48.160 as well): after an HTTP/2 GOAWAY, the
  requests sent again all waited for one new connection and could exceed the server's limit of streams once more, so
  the style sheets failed after two tries. A request sent again no longer waits to share a connection, and the last of
  now three tries goes over HTTP/1.1. A stream the server resets in the middle of its body still fails, as in other
  browsers, since part of the response has reached the page already; under many reloads in a row heise.de did that
  now and then.
- `StringUtils::count()` with a needle longer than the text computed a negative length that wrapped around and read past
  the end of the string; it crashed the sandbox diagnostics test, which counted lines in an empty log. It now returns 0.
- The sandbox diagnostics tests expected log lines that release builds never write, since `LADYBIRD_SANDBOX_DEBUG` only
  works in developer builds; in release builds they now check that nothing is logged.

## 2026.48.161 – 2026-12-03

### Automatic hyphenation and accent-color for sliders and progress bars
- `hyphens: auto` hyphenates German and English text, as Firefox does: words of five letters or more may break at
  their syllables, with a hyphen at the end of the line, and at least two letters stay on each side (three at the end
  of English words). The language comes from the `lang` attribute; text in other languages or without a language stays
  as it was, as the standard asks. Before, long words such as "Donaudampfschifffahrtsgesellschaftskapitän" ran out of
  their box.
- The patterns are those of the hyph-utf8 package: German in reformed spelling (MIT license) and American English
  (free to copy and change); their notices are in `Libraries/LibWeb/Rust/src/layout/hyphenation/LICENSE.txt` and on about:licenses. They are
  built into the browser, so they work the same on Linux and Windows and need no file access from the sandboxed
  renderer. A renderer parses a language's patterns only when a page first hyphenates text in it, into a sorted table of
  about a megabyte for German.
- Words with digits, hyphens, apostrophes or soft hyphens of their own and the parts of web and e-mail addresses stay
  whole. The hyphenation points are soft hyphens of the rendered text only: `innerText`, copying, find in page and the
  caret see the text as the page wrote it, and find in page now also finds words across soft hyphens, as other
  browsers do. A word that an inline element or an out-of-flow box splits is hyphenated as the whole word.
- Not yet: line breaking does not go back past an out-of-flow box inside a word to an earlier hyphenation point, with
  the page's own soft hyphens as well; that test (hyphens-out-of-flow-002) is skipped.
- `accent-color` now also colors the filled part and the thumb of a slider (`input type=range`) and the bar of
  `progress`, as in Chrome and Firefox; checkboxes and radio buttons had it already. `meter` keeps its green, yellow and
  red, as in the other browsers.

### Autoplay blocked by default
- Autoplay is blocked by default now: websites start neither video nor audio by themselves, also muted ones, until the
  user clicks in the page. Before, 2026.48.160 asked about media with sound, and earlier versions blocked only sound.
- Profiles that still had the former default switch to blocking once: "Ton blockieren" from 2026.48.159 and earlier,
  "Fragen" from 2026.48.160. Any other default the user chose stays, and so does every site's own setting.
- "Bei Ton fragen" stays available as a default under Settings → Berechtigungen, and sites can still be allowed or
  blocked one by one there and in the site menu.
- Tests keep the web platform's own autoplay behavior (inaudible media plays), so test results do not depend on the
  browser's default.
- Tested in a separate test profile: a profile made with the published 2026.48.160 package (asking, one site allowed)
  blocks a muted video on another site after the update and still plays the allowed site; a new profile blocks without
  a prompt. Cold start with 36 pinned tabs: the tab in front loaded after about 2 s, all 36 after 8 s, no crash.

### New tab: favorites move only within their row
- A favorite being dragged could be pulled out of its row: it followed the pointer up and down, was cut off by the row
  and vanished from view, and wherever it was let go the new order was saved. It now moves only sideways and never
  past the ends of the visible row, the other favorites glide aside, and when let go it snaps into its new place, as
  in Brave and Chrome. Let go away from the row, or with Escape during the drag, it goes back to where it was and
  nothing is saved. A drag that leaves the window no longer gets stuck, and a drag that ended outside a tile no longer
  swallows the next click on it.
- Favorites can now also be moved with the keyboard: Space picks up the focused favorite, the arrow keys or Home and
  End move it, Space or Enter puts it down and Escape puts it back. Screen readers announce the position. With reduced
  motion in the system the tiles move without gliding.

### Tests: camera permission
- The unit test of the permission store still expected that "camera" is no permission, which has been wrong since
  camera support came; it now checks that "camera" round-trips and that the camera default survives the snapshot.
  Only the test changed, the browser behaves as before.

## 2026.48.160 – 2026-12-03

### Pages look and load as in other browsers
- Compared with Brave and Firefox on test pages (text, fonts, forms, colors, dark mode, emoji) and on Wikipedia, heise,
  tagesschau, Spiegel, golem, GitHub, MDN, BBC, YouTube, Amazon, eBay and wetteronline, in a separate test profile.
- heise.de and other servers that end an HTTP/2 connection with GOAWAY when the first requests of a page exceed their
  limit of streams: the browser sent none of those requests again, so the style sheets of heise.de failed with "Stream
  error in the HTTP/2 framing layer" and the page appeared without any styling. A request without side effects (GET,
  HEAD, OPTIONS) whose response has not started yet is now sent again on a new connection, at most twice, as other
  browsers do.
- Fonts a page names that the system has under another name: Arial, Helvetica, Times New Roman, Courier New and other
  families came out in the default sans-serif font, with other widths and line breaks. The browser now takes the font
  the system's font configuration puts in for them with the same metrics (Liberation Sans, Nimbus Sans, Liberation
  Serif, Liberation Mono), as Firefox and Chrome do. Only substitutes the configuration names for that family count,
  quoted generic names stay names, and with the fingerprinting protection a page still finds only common families.
  Answers of the font service are kept per renderer, so pages that list many families ask only once.
- Text in a family the system does not have and without a generic family is set in the serif font, the initial family,
  as in other browsers, instead of in the interface's sans-serif font.
- Dates, times and numbers follow the user's first language: `toLocaleString()`, `Intl` without a locale and date and
  time fields show 3.12.2026 and 12:30 for German instead of 12/3/2026 and 12:30 PM. A language the data does not know
  with its region falls back to the language. Renderers of tests keep English.
- Form controls speak German: file fields say "Datei auswählen" and "Keine Datei ausgewählt", submit and reset buttons
  without a label "Senden" and "Zurücksetzen", and `validationMessage` says what is wrong ("Bitte füllen Sie dieses
  Feld aus.", "Bitte geben Sie einen gültigen Wert ein.", "Der Wert ist zu klein." ...) instead of "Invalid form".
- Still different from Chrome and Firefox: `hyphens: auto` does not break words yet, `accent-color` colors checkboxes
  and radio buttons but not sliders and progress bars, and the bundled fontconfig 2.17 does not understand some rules of
  newer systems (Fedora 45 ships 2.18) and warns about them; the fonts it picks are not affected.

### Autoplay asks by default
- Autoplay has a new level "Fragen", now the default: when a page wants to play video or audio with sound by itself,
  the browser asks once per site in the style of the other permission prompts ("Automatisch abspielen?", with
  "Erlauben" and "Nie erlauben"). Muted videos keep playing without a question. "Erlauben" saves the site as allowed and
  reloads the page so its media starts; "Nie erlauben" saves it as "Ton blockieren". Closing the prompt decides nothing,
  and the next page of the site asks again. The question comes from the frame that wanted to play, so an embedded
  player is asked about by its own host.
- Profiles that still had the former default "Ton blockieren" switch to "Fragen" once, as every profile saved that
  value without a choice of the user's. Allowing or blocking everything stays as set, and so does every site's own
  setting. Older versions that read "Fragen" fall back to their own default.
- Settings → Berechtigungen offers "Bei Ton fragen" for autoplay; a site of its own is still allowed or blocked. The
  site menu shows "Fragen" for the default and reads "Standard (…)" instead of "Default (…)".
- The banking window never asks and plays nothing with sound by itself.
- Tested in a separate test profile on YouTube and on a local page with an audible video: the prompt comes up,
  "Erlauben" starts playback after the reload, "Nie erlauben" keeps it paused and the site is not asked again.

### Faster start with many pinned tabs
- On start, only the tab in front loads right away. Pinned tabs first show the icon and title that the history knows
  for their page, and load in the background once the tab in front has loaded: at most two to four at the same time
  (a quarter of the processor threads), each next one as soon as one has finished, or after 10 seconds at the
  latest. Before, every pinned tab got its own page and process at once, 120 ms apart, and the window built all of
  them before showing anything. Unpinned tabs still load only when they are selected. A pinned tab that is clicked
  before its turn loads right away.
- Measured in a separate test profile with 36 pinned tabs, each a different local website with about 1 MB of
  script, one process per tab, on a machine busy with other builds (median of four alternating runs each): the tab
  in front finished loading after 2.8 s instead of 5.0 s, building the restored window took 0.1 to 0.3 s instead of
  2.2 to 2.7 s on the main thread, and 3 s after the start 4 page processes were running instead of 27. All pinned
  tabs were loaded after about 10 s as before; memory at the end is unchanged.
- Works the same on Linux and Windows; sandbox and site isolation are unchanged.

## 2026.48.159 – 2026-12-03

### Cameras: plugging in and out, preferred camera, current Media Capture standard
- A USB camera plugged in while a page is open is found at once: pages that already listed the cameras (Jitsi Meet and
  other call sites) get a `devicechange` event and see the new camera in `enumerateDevices()`, so it can be picked in
  the call without reloading. Before, only microphones and speakers were announced, and a new camera appeared only
  after a reload. The browser watches for cameras only once a page asked for them (a watch on `/dev` for V4L2 on Linux,
  device notifications through Media Foundation on Windows), and several changes in a row are announced once.
- A camera unplugged during a call ends its video track (`ended`), so the page notices and can switch to another
  camera; before, the last picture stayed frozen.
- Settings → Website-Berechtigungen has a new row "Bevorzugte Kamera": the chosen camera is offered to websites first,
  so it is the one a site opens by default; in a call every connected camera can still be chosen. The camera is kept
  by its system id and its name, so it is found again on Linux after it was plugged into another port; an unplugged
  preferred camera stays chosen ("nicht angeschlossen") and is used again once it is back. The list is read only
  while the permissions tab is shown.
- `getUserMedia()` with a required `deviceId` that no camera or microphone has now fails with an `OverconstrainedError`
  (constraint `deviceId`) as the Media Capture specification asks, so sites can tell it from a missing device and
  retry with looser constraints; before, it was a `NotFoundError`. The `OverconstrainedError` interface exists in
  pages (WPT idlharness: 10 more tests pass).
- `MediaStreamTrack.getCapabilities()` now describes camera tracks (size, aspect ratio, frame rate, device id, resize
  mode) and microphone tracks (sample rate, channels); before, it returned an empty object.
- Checked with the test camera in a separate test profile: a camera plugged in later fires `devicechange`, the
  preferred camera comes first, a page opens the camera it picks by its id, an unknown id fails with
  `OverconstrainedError`, video in a call and the permission checks still work; the settings row lists, saves and
  updates the cameras. No real USB camera was attached on the test machine, so plugging a real camera in and out was
  not tried; Windows is untested (built for, not run). Cameras that Linux offers only through PipeWire and libcamera
  (some laptop cameras with Intel IPU6) are still not supported, since Qt Multimedia reaches cameras through V4L2.

## 2026.48.158 – 2026-12-03

Not released on its own: these changes reached users with 2026.48.159.

### Security: password autofill, look-alike banks, address bar, downloads, extensions
- Passwords: a page that loads with a sign-in form gets its saved password filled in by itself only over HTTPS (or
  another secure origin) and only into a password field the user can see: not hidden, not transparent, not
  `visibility: hidden`, at least 4 by 4 pixels. The page is checked again right before the password goes in, as it
  may have hidden the field meanwhile. Before, a page sent unencrypted, or a script on the page with an invisible form,
  got the password without the user doing anything. On such pages the user still picks the sign-in with a click into
  the field. The browser process checks the secure origin as well, so a compromised renderer does not get around it.
- Banking: a domain that only matches one of the name patterns (such as `sparkasse-*.de`, `vr-*.de`, `rb-*.de`) but is
  not in the shipped list or the user's own banks no longer looks like a bank: the address field stays plain instead
  of the quiet red of bank sites, the dialog is titled "Unbekannte Seite mit Banknamen" and says that it may be a fake,
  and no answer is preselected. Known banks behave as before.
- Address bar: a user name and password in the URL (`https://bank.example@evil.example/`) are no longer shown, so the
  real host is always in view and a long user name cannot push it out of the field. A password in the URL is not shown
  on screen any more either. The suggestions of the address bar leave them out as well.
- Downloads, file names: bidirectional controls (U+202A–U+202E, U+2066–U+2069, U+200E/U+200F, U+061C) and other
  invisible characters are removed, so `rechnung<RLO>fdp.exe` can no longer pose as `rechnungexe.pdf`; control
  characters too. `\ / : * ? " < > |` become `_` on every system (on Windows `:` wrote into a hidden stream of
  another file), trailing dots and spaces and leading spaces go, a leading dot becomes `_` (no hidden files), Windows
  device names such as `CON`, `NUL`, `COM1` or `LPT9` get a `_` in front, and bytes that are not UTF-8 become `_`.
  New unit tests in TestLibWebCommon.
- Downloads, Windows: every download carries the Mark of the Web (`Zone.Identifier` stream, ZoneId=3, with the
  address it came from unless it is a private download), so SmartScreen, Office's Protected View and the warning
  before running a program check it. macOS keeps its quarantine flag. Not yet tested on a real Windows system.
- Extensions: a file whose extension has the same id as an installed one (same name or Firefox id) replaces it and its
  data. The settings now say so before installing ("ersetzt die installierte Erweiterung … und übernimmt ihre
  Daten"), list the permissions the new version asks for beyond the old one, and the button reads "Ersetzen". The
  browser replaces an installed extension only when the page confirmed it, so nothing is replaced silently.

## 2026.48.157 – 2026-12-03

### Permission prompts in the style of the browser's dialogs, wider call card
- The prompts for notifications, location, microphone and camera look like the browser's other dialogs: a symbol in a
  softly tinted circle with a color per permission (notifications violet, location green, microphone orange, camera
  teal), a short question ("Benachrichtigungen erlauben?"), the site and what it asks for, and the answers as buttons
  side by side. Allowing is the one button in the accent color of the chosen theme, the others are plain; a line below
  says the answer can be changed in the site settings. The buttons read "Immer erlauben", "Nur dieses Mal" and "Nie
  erlauben" (notifications: "Erlauben", "Nie erlauben"); before, all answers were the same grey bars, the first one
  "Während des Besuchs der Website erlauben". The notice that the system denies the microphone is drawn the same way,
  with "Einstellungen öffnen" as the main button.
- The prompt to save or update a password follows the same design, with a lock symbol and a field for the username.
- Wrapped text in these prompts was measured before the style sheet's font sizes applied and could be cut off; the
  prompts now polish their labels before sizing themselves.
- New tab: the call card is wider (up to 340 pixels), so "Video- und Sprachanruf über Jitsi Meet, ohne Konto." stays on
  one line; the statistics keep their width, so they no longer reach under the call card in windows about 1000 to 1100
  pixels wide.
- Checked in a separate test profile in light and dark themes and at window widths from 900 to 1440 pixels.

## 2026.48.156 – 2026-12-03

### Element blockieren: hidden elements can be shown again, cookie layers as a whole
- Right after "Element blockieren…", a bar above the page says what was hidden and offers "Rückgängig" and
  "Verwalten". Before, the only way back was to find the rule in the raw text of the own filters.
- The site menu in the address bar has a row "Von dir ausgeblendet" with the number of hidden elements; its list shows
  each one with "Anzeigen", and "Alle anzeigen" for all of them. The context menu offers "… ausgeblendete Elemente
  wieder anzeigen" on sites with hidden elements. Settings → Inhaltsblockierung has a new list "Ausgeblendete Elemente",
  sorted by website, with "Anzeigen" per element and "Alle anzeigen" per site. Every way back takes out only the
  rules of those elements; the own filters stay as the user wrote them otherwise. Showing an element again can be taken
  back from the bar as well.
- Cookie notices and similar layers over the page (welt.de, spiegel.de, other sites with Sourcepoint): the dialog
  offered the frame inside the layer first, which left an invisible layer over the page that took every click, and the
  page could not scroll, because such pages stop scrolling while the layer shows. The outermost layer fixed over the
  page now comes first ("Ebene über der Seite, z. B. Cookie-Hinweis"), and with "Bildlauf der Seite wieder erlauben"
  (on by default) a rule for the site lets the page scroll again. That rule goes when its layer is shown again.
- Ids with a changing number, such as `sp_message_container_1173394`, become a rule on the part that stays
  (`div[id^="sp_message_container_"]`), so the rule still holds on the next visit.
- Areas many times as tall as the window and rules that would hide more than 50 elements are no longer offered, as
  they would hide most of the page.
- The dialog names what each choice is (layer, embedded content from a host, picture from a host, background picture,
  the clicked element, the area around it) instead of only a CSS selector, and points to where hidden elements can be
  shown again. With nothing to offer, it says to right-click the ad or the element itself.
- The close button of the bars above pages is labelled "Schließen" instead of "Dismiss".
- Tested on welt.de and spiegel.de in a separate test profile: hidden elements stay hidden after a reload, after a
  browser restart and when the page inserts them later with JavaScript.

## 2026.48.155 – 2026-12-03

### Security: local files on Windows, renderer sandbox, update installation
- Windows: a page opened from a local file may now read only what its root covers, as on Linux and macOS. The browser
  checks the root against the path of what it actually opened (`GetFinalPathNameByHandleW`, with links, junctions and
  short names resolved), so neither a link nor a path swapped after the check reaches another file. Before, a local
  HTML file could read any file of the user, for example `file:///C:/Users/...`, as a subresource. Paths are compared
  there without regard to case and slashes, and a drive, a network server or a whole network share is never granted as
  a folder, nor is the home directory or a folder holding the profile (that protection did not take effect on Windows
  before either). Not yet tested on a real Windows; the new code was syntax-checked with the Windows headers.
- Systems without a renderer sandbox (anything but Linux, macOS and Windows, such as FreeBSD) no longer run page
  processes unconfined: the renderer refuses to start there, and the build warns about it. Developer builds can still
  pass `--disable-sandbox`.
- Browser update on Linux: the installation no longer runs as root on the package in the user's directory, which other
  software running as the user could have swapped while the password was typed. pkexec now runs a helper of the
  installed package, `dumango-install-update`, which copies the package into a directory that only root can change,
  checks that copy against the SHA-256 from the signed release list, installs only a package named dumango-browser
  and only that copy. The SHA-256 comes from the signed list itself instead of from the file on disk. The browser
  uses the helper only if root alone can change it and every folder above it; the password prompt says "Dumango
  Browser möchte sein Update installieren". On Ubuntu, Linux Mint and Debian, PackageKit still installs the package
  where it runs, with its own password prompt; the helper serves there when the browser falls back to pkexec.

## 2026.48.154 – 2026-12-03

### Error page: names blocked by a DNS filter
- When the DNS server of the network (a router, Pi-hole or AdGuard) or the hosts file blocks a name, it answers with
  0.0.0.0 or `::`. The browser then tried to connect there, which reaches this device instead of the site, and showed
  "Der Server antwortet nicht" (for example for chat.z.ai), even though other browsers with secure DNS load the site.
  Such a name now ends with its own error, and the error page says that a DNS filter blocks the address and how to get
  past it (choose a secure DNS provider under Settings → Network → DNS, or allow the address in the filter). Nothing
  connects to the unspecified address any more. Hosts written as an address, such as `http://0.0.0.0:8000/`, are not
  affected.
- With "Nur HTTPS verwenden" on, such a name no longer leads to the warning that the site offers no secure connection
  with the offer to load it over HTTP, which would not help.
- The error page of a blocked request (a port that browsers do not allow, mixed content, the page's security policy or
  the content blocker) is now in German too, instead of "Request was blocked".

### Browser update on Ubuntu, Linux Mint and Debian through PackageKit
- The one-click update now installs the .deb through PackageKit, as GNOME and KDE do, which every Ubuntu and Mint
  desktop has. The system asks for the password in its own dialog; pkexec is no longer needed for it and is only used
  where PackageKit does not run. The browser still never sees the password. Fedora keeps installing the RPM with rpm
  behind pkexec.
- The PackageKit transaction is interactive and in the user's language; a cancelled or refused password prompt, an
  installation that waits for another one ("cannot get lock") and other failures end in the same dialogs as with pkexec,
  with "Erneut versuchen" and the kept, re-checked package where another try can help.
- Tested in Ubuntu 26.04 with PackageKit and polkit: the package installs from the private download directory, and a
  request without authorization ends as not authorized without installing anything.

## 2026.48.153 – 2026-12-03

### Browser update on Ubuntu, Linux Mint and Debian
- The .deb package now recommends `pkexec`, which asks for the password when the browser installs an update itself.
  Ubuntu no longer installs it by default, so the one-click update could not start there; apt installs recommended
  packages by default.
- When pkexec is missing all the same, the message names the package to install (`sudo apt install pkexec` on .deb
  systems, polkit on Fedora) instead of only pointing to the software manager.
- While the system is installing other software, such as the automatic updates of Ubuntu, apt ends at once ("Could not
  get lock"). The browser now says that another installation is running, keeps the checked package and offers
  "Erneut versuchen" a few minutes later without a new download, instead of reporting a failed update.

## 2026.48.152 – 2026-12-03

### Browser update: cancelled password prompt handled cleanly
- Cancelling the password prompt of the installation no longer reports a failed update: a neutral dialog "Update
  abgebrochen" says that nothing was installed and the current version stays unchanged, and offers "Erneut versuchen".
  The package that was already checked against the signed release list is kept for that, so another try needs no new
  download; before the try its SHA-256 is checked again, and a changed package is refused. "Später" or quitting the
  browser deletes it.
- When the system does not allow the installation or no polkit agent can ask for the password (pkexec exit code 127),
  the dialog says so ("Update nicht erlaubt") instead of claiming the prompt was cancelled, and also offers another try.
- When pkexec cannot be started at all, the browser now says so and points to the system's software manager. Before,
  the install dialog stayed at "Wird installiert…" forever with its cancel button disabled, and the browser kept
  thinking an update was running, so it no longer offered a restart after an update installed from outside.

## 2026.48.151 – 2026-12-03

### Web compatibility: fixes from a test run against popular sites, WPT and Test262
- YouTube no longer crashes: the renderer stopped in a loop on the start page and on every video. When a service worker
  registration was removed while the job ran on a worker thread, the browser looked for the pages of the main thread
  from that thread, which is not allowed. The service worker jobs now only reach the pages of the agent they run in.
- Crash reports of the main browser process work again. The Hub makes itself non-dumpable so that other programs cannot
  read the unlocked keys from its memory; after that its own memory could no longer be opened for reading the stack of
  a crash ("Could not prepare Browser crash reporting: Permission denied"). It is now opened just before.
- `navigator.credentials.get()` follows the Credential Management spec for password and federated credentials: a silent
  request ends with `null` (saved logins stay in the browser's own password manager and are never handed to a site),
  other requests need a user activation, unknown or mixed credential types are rejected with `NotSupportedError`, an
  aborted signal rejects with its reason. Before, every such request failed with an internal "not implemented" error,
  which broke scripts of Facebook, for example. `store()` and `create()` without a public key are rejected with
  `NotSupportedError`, `preventSilentAccess()` resolves. Nine more WPT subtests pass.
- WebAuthn JSON API: `PublicKeyCredential.parseCreationOptionsFromJSON()`, `parseRequestOptionsFromJSON()` and
  `PublicKeyCredential.prototype.toJSON()`. Sites such as the Discord login use them for passkeys; the login now offers
  "sign in with a passkey" instead of failing with a script error. Invalid base64url is rejected with `EncodingError`.

## 2026.48.150 – 2026-12-02

### Content blocker: tested end to end, also across restarts
- New WebDriver test `test-webdriver-content-blocker-lifecycle.py`: a subscription is loaded and applies, an update
  replaces its rules, the list and the whole blocker are switched off and on again, and an own rule of the kind
  "Element blockieren" adds hides its element. After a restart, with the list's server gone, the stored list, the own
  rule and the stored index apply on the first load at once; the index is not built again.
- "Element blockieren" works out its offers in LibWeb now, where `internals.elementBlockingCandidates()` reaches it. The
  new test `content-blocker-element-blocking-candidates` checks a click into an ad frame, a background picture and
  elements without names of their own, and that the offered rules hide the frame and take away the picture.
- Checked by hand in the test profile with the built-in lists: EasyList, EasyList Germany, EasyPrivacy and the lists of
  uBlock Origin load fresh from the net and switch off and on; 18 important sites load as before, and welt.de shows no
  AdShield request.

## 2026.48.149 – 2026-12-02

### Content blocker: AdShield on welt.de, "Element blockieren" for ads in frames and backgrounds
- welt.de kept showing a large banner at the top and a skyscraper on the right. They came from AdShield, which shows
  blocked ads again and loads itself from a domain that changes every few days, before filter lists and DNS blockers
  such as Pi-hole or Ferrous DNS know it (today `fabulouskoala.com`, which made more than 200 requests per page view).
  The browser now blocks AdShield's loader and what it fetches by the shape of their addresses, whatever the domain,
  on welt.de, bild.de and the other sites of the same publisher.
- "Element blockieren" said "Für dieses Element lässt sich keine Regel erstellen" for ads, as these sit in frames,
  mostly of about:blank, whose rules would not apply to the page. A click into a frame now offers the frame in the page
  itself and the areas around it. An element whose ad is its background picture, such as a "skin" around the page,
  also offers "Hintergrundbild entfernen", which keeps the element and takes away the picture
  (`:style(background-image: none !important)`); this works for the page body too.
- The stored index of the filter lists is rebuilt when the browser's own rules, scriptlets or stand-ins change, not
  only when the lists do. Before, an update kept the old index while the lists stayed the same, so the rules for welt.de
  of 2026.48.147 only took effect once a list had been updated.
- New Rust tests for the AdShield rules and the index.

### DNS: own DNS servers are easier to set up, and a failing one is named on the error pages
- When no site can be found, the error page now points to the DNS server in the settings, which may not be reachable.
  The HTTPS-Only warning "… bietet keine sichere Verbindung an", which appears for every site when the DNS server does
  not answer, now says that this then lies with the connection or the DNS server rather than with HTTPS.
- The server field accepts whole addresses such as `192.0.2.10:53`, `udp://…`, `tls://…`, `https://…/dns-query` and
  `[::1]:53` and fills type, port and path from them. Wrong input, such as `http://` or a path, is explained below the
  field instead of being saved, and a UDP server on port 80, 443 or 8080, which is usually the server's web interface,
  gets a hint that DNS is on port 53. The settings explain how to set up a DNS server in the home network.
- A DNS server in the home network, such as Ferrous DNS, worked as set before as well: every lookup went to it. It did not
  block the ads on welt.de because it did not know AdShield's new domain either.
### HTTP disk cache: automatic size, at most 1 GiB
- The disk cache could take up to 5 GiB by default, more than other browsers use (Firefox caps its automatic size at
  1 GiB, Chrome and Brave size theirs from the free disk space). The default is now an automatic size: 2 % of the free
  space of the profile's drive, at least 80 MiB but never more than a tenth of the free space, and at most 1 GiB. The
  limit applies to all caches of the profile together, including the caches of single sites.
- The setting "Maximale Größe des Festplatten-Caches" under Settings → Advanced takes 0 for the automatic size (the
  new default) or a fixed size in MiB, and tells which size currently applies. A fixed size still shrinks when the
  drive runs low on space, as before.
- Profiles that still had the former default of 5120 MiB switch to the automatic size once; a size the user chose
  stays. Lowering the limit now removes the least recently used entries right away, also when a cache grew under the
  former larger limit, instead of waiting for the next response to be stored.
- Same code on Linux and Windows; the free space is read through the platform's own call on each.

### Bank detection: search engines are never taken for a bank
- After a search with Startpage, the address field turned red and a bar called the results page a bank's site. The
  banking window of versions 2026.48.15 to 2026.48.23 saved every site opened from its address bar among the user's
  banks, a search engine too, and since normal windows also know the banks saved there, every search with that engine
  looked like a bank's page. The query of a search played no part; the detection only ever looks at the host.
- The pages of a search engine (Bing, Brave, DuckDuckGo, Ecosia, Google, Kagi, Mojeek, Startpage, Yahoo, Yandex and the
  user's own engines, with or without "www.") are now never a bank's, in normal windows and in the banking window,
  whatever list names their domain. Such old entries leave the list of saved banks when the settings load, the
  banking window no longer offers "Als Bank speichern" on a search engine, and the real banks stay: Google Pay,
  Amazon Pay, PayPal, savings banks and the user's own banks are recognized as before.
- Works the same on Linux and Windows (the banking window itself still waits for the checked renderer sandbox on
  Windows). New regression tests search for banks with every built-in engine.

### Google Safe Browsing: a stored key is shown clearly and travels more safely
- The settings show a stored API key with a green mark ("Schlüssel gespeichert") and the buttons "Ändern" and
  "Entfernen"; the field to type a key appears only when there is none or it is being changed, and it empties right
  after saving. The page learns only whether a key is there, never the key itself. A key also stays stored while the
  protection is turned off, and the line says so.
- If no system keystore is available, the line warns in orange that the key lasts only until the browser quits,
  instead of claiming it was saved. The key is never written to a plain file.
- The key is sent to Google in the `X-Goog-Api-Key` header instead of the address, so it no longer shows in request
  URLs, logs or error messages. Keys with characters an API key does not have are turned away before they reach a
  header.

## 2026.48.148 – 2026-12-02

### Site settings: notifications can be decided for every secure site
- The site settings popover showed the notifications permission only once the page had asked for it, so a site could
  not be allowed or blocked beforehand. Every site with an encrypted connection now has the row (Erlauben, Fragen,
  Blockieren); sites without encryption cannot show notifications and have none. Other permissions still show once
  the page asked for them or the user decided.
- While notifications are turned off for all sites in the settings, the row says "Für alle Websites aus" instead of
  offering a choice that would change nothing; the site's decision is kept for when they are on again.

### Memory of background tabs: honest numbers, repeated release, shown in the tab preview
- On Linux, the memory a renderer already freed stayed counted for it: the allocator and the garbage collector mark
  freed pages with `MADV_FREE`, and the kernel takes them back only once memory runs short. In a test, 673 of the
  748 MB of a renderer were such memory. The task manager, the tab previews, the choice of the tab to unload and the
  memory limit of a renderer now leave it out. Finding it walks every page of a process (about 75 ms for 800 MB), so
  it is found on a background thread at most every 30 seconds; before a renderer is ended for its memory use, it is
  checked again.
- Tabs that stay in the background, such as pinned mail or chat tabs, which are never unloaded, are asked to release
  their caches and garbage again every 15 minutes, not only once 10 seconds after they were hidden, but only if their
  page used at least 2 seconds of processor time since, so idle pages cost no garbage collection. Pinned tabs stay
  loaded, logins, form input, media and downloads are kept, and process isolation is unchanged.
- The preview of such a tab tells how much memory it gave back in the background ("Im Hintergrund 120 MB freigegeben,
  bleibt geladen"), apart from the line of a tab that the memory saver unloaded.
- Windows counts only committed memory, which freed memory is no longer part of; the repeated release and the line in
  the preview apply there as well.

## 2026.48.147 – 2026-12-02

### Content blocker: redirects, trusted scriptlets of uBlock Origin, empty ad boxes on welt.de
- `$redirect` and `$redirect-rule` rules now load a harmless stand-in instead of only blocking: an empty script
  (`noopjs`), empty text, HTML, CSS and JSON, transparent images (`1x1.gif`, `2x2.png`, `3x2.png`, `32x32.png`), short
  silent audio and video, empty VAST/VMAP answers, and stand-ins for Google Publisher Tag, Google Tag Manager, Google
  Analytics, AdSense, Amazon apstag, Outbrain, comScore, Chartbeat, FingerprintJS and Optimizely. Pages whose scripts
  wait for a blocked ad or tracking script keep working, and their checks for blocked scripts no longer fire. Requests
  that need a CORS check are only blocked, as before. The stand-ins are written for Dumango Browser.
- The lists of uBlock Origin, and only these (built in and loaded from its own site), may now use the scriptlets that
  uBlock Origin allows only for its own lists: `trusted-set-constant`, `trusted-prevent-fetch`, `trusted-prevent-xhr`,
  `trusted-set-cookie`, `trusted-set-local-storage-item`, `trusted-set-attr`, `trusted-replace-node-text`,
  `trusted-replace-fetch-response`, `trusted-replace-xhr-response`, `trusted-replace-argument` and
  `trusted-prevent-dom-bypass`. On welt.de this answers the video player's ad request with an empty VAST answer. Rules
  from other lists, subscriptions and the own filters cannot use them: the browser marks the trusted lists when it
  loads them and turns any such mark inside a list into a comment. Even trusted rules never set event handlers or
  `javascript:` addresses.
- New scriptlets for all lists: `json-prune-fetch-response`, `json-prune-xhr-response`, `no-requestAnimationFrame-if`,
  `bab-defuser` (BlockAdBlock) and `popads-dummy`.
- welt.de: the empty ad boxes with the label "Anzeige" that stayed behind blocked ads are hidden. The browser adds such
  rules for sites that the lists otherwise handle well.
- `!#if` blocks of one list no longer reach into the next one.
- New tests: Rust unit tests of the content blocker (trusted lists, redirects, `!#if`), and the WebDriver test of
  scriptlets also checks a redirect, `json-prune-fetch-response` and that the own filters cannot use trusted scriptlets.
## 2026.48.146 – 2026-12-02

### Security keys: sign-in with a PIN-only key on sites that require user verification
- Sites that require the user to be verified (`userVerification: "required"`), such as admin logins, rejected the
  sign-in with a YubiKey ("user was not verified"). The browser sent such a key, which verifies the user only with its
  PIN, just the CTAP "uv" option instead of asking for the PIN first, and the key then answered without verifying the
  user. Following CTAP 2.1, the browser no longer sends "uv" alone to a key without a built-in check (fingerprint): a
  key that verifies with its PIN gets the PIN (via a pinUvAuthToken), for registration as well as for sign-in.
- A security key with a PIN is now always asked for it, on every site, also when the site does not ask for user
  verification. Whoever only holds the key cannot sign in with it. Keys with a fingerprint check it instead.
- The browser checks the answer of the key before the site gets it: the user must have been present, and verified when
  the site requires it. An answer without verification asks for the PIN, or ends with an error, instead of being
  rejected by the site.
- Windows: "preferred" user verification was handed to Windows' WebAuthn as "discouraged", so keys were not asked for
  their PIN; the browser now never passes "discouraged", so Windows asks a key with a PIN for it as well. A sign-in
  without verification on a site that requires it ends with an error there as well.
- libfido2 errors of a security key are written to the log, which helps with keys that behave differently.

## 2026.48.145 – 2026-12-02

### Cookie fields stay in the network process
- RequestServer no longer passes `Set-Cookie` and `Set-Cookie2` fields of responses on to the processes it serves.
  It already stored the cookies itself, through the browser process, before the response moved on, so nothing used
  them there; but a compromised renderer could read the values of HttpOnly cookies and of every cookie the response set
  from them. Now no renderer holds an HttpOnly cookie by any path, as with the network service of Chromium.
- A `Cookie` or `Cookie2` field that a client sends with its request is dropped. RequestServer sets the Cookie field
  from the cookie jar itself; before, a renderer's own field went out beside it.
- Tests and WebDriver sessions, which inspect and override cookie fields (`network.continueRequest` with cookies),
  still see and send them: the browser starts RequestServer with `--clients-may-handle-cookie-fields` then, and test
  mode implies it. `document.cookie`, the Cookie Store API and sign-ins are unchanged; they already went through the
  browser process, which never hands HttpOnly cookies to a page.
- The developer tools no longer list `Set-Cookie` among a response's fields.
- New tests `cookie_fields_stay_in_the_network_process` and `cookie_fields_reach_clients_of_tests_and_webdriver`.

### Renderer sandbox on Windows
- WebContent processes on Windows now start confined, before their first instruction: with a restricted token (all
  privileges but folder traversal removed, the Administrators, local administrator and Power Users groups kept only to
  deny access) at low integrity, in a job object that allows no further process and denies the clipboard, global atoms,
  the desktop, display and system settings, logging off and the USER objects of processes outside the job, and with
  the exploit mitigations heap termination, forced and high-entropy bottom-up ASLR, forced relocation, no extension
  point DLLs and no DLLs labelled low integrity, plus the policy that forbids child processes. JavaScript and
  WebAssembly keep compiling to machine code, so dynamic code stays allowed.
- Low integrity keeps a compromised renderer from writing the user's files and registry, from opening the browser or
  other processes of the user and from sending messages to their windows. Handles reach it through the browser's handle
  broker, which already copied them in, so it needs no access to other processes.
- A Windows release that refuses the mitigations still gets the token and the job. If the token or the job cannot be
  set up, the renderer does not start at all. Inside, the renderer removes any privileges left, lowers itself to low
  integrity if it was started above it (and exits if that fails), and turns on the extension point and image load
  mitigations again.
- `--disable-sandbox` (developer builds only) and process statistics (`--stats-log-dir`, which the renderer writes
  itself) start renderers unconfined.
- Not yet tested on a real Windows: the code was only checked to compile against the Windows API headers. Reading
  files of the user is still possible at low integrity (an AppContainer would close that, but it also blocks the
  loopback sockets that the IPC uses today). The banking window stays unavailable on Windows until the sandbox has been
  checked there.

## 2026.48.144 – 2026-12-02

### Memory saver: keep sites active, smarter choice, memory leak fixed
- New list "Immer aktiv lassen" under Settings → Tabs und Speicher: the tabs of the sites on it (and of their
  subdomains) stay loaded however long they are hidden, as in Brave, for example for web apps. Only when the system
  is about to run out of memory and no other tab can go is one of them unloaded, so that not all tabs are lost. The
  task manager names the list as the reason a tab stays loaded. The list is stored in `Settings.json` (`tabs` →
  `keepActiveSites`), checked and limited to 500 entries; other settings pages that write the tab settings, such as
  the welcome page, leave it untouched.
- Memory leak fixed: a tab that was unloaded or closed while its renderer process still showed another tab of the same
  site stayed completely in memory. The event loop's list of navigables with an animation clock lane kept the destroyed
  page alive, as it was only cleaned up while tasks ran, and an idle page runs none. A destroyed navigable now leaves
  the list at once. Measured with two tabs of one site (one with about 200 MiB of page data): before, the renderer
  kept every byte after unloading; now the memory is released about two seconds later.
- After such a page goes away, the garbage collector also gives the blocks it emptied back to the system instead of
  keeping them for later allocations.
- When memory runs short, the tab that is expected to free the most memory, weighted by how long it was not looked at,
  goes first (before: only the one hidden longest). Tabs that let a process exit still go before tabs that share their
  process.
- A renderer process near its memory limit no longer risks losing all its tabs: besides releasing memory, the browser
  unloads its hidden tab that was looked at least recently (after 30 seconds in the background).
- Emergency unloading no longer waits too long: when the system is about to run out of memory, a tab only needs to be
  hidden for 30 seconds (before 2 or 10 minutes depending on the mode).
- With a single open tab, the pages kept for going back and forward were never released under memory pressure, as the
  check stopped when no background tab existed. The check now also runs while any tab keeps such pages.
- An unloaded tab now stays in its tab group.
- The task manager tooltip "Stays loaded:" is German now ("Bleibt geladen:").
- New test `test-webdriver-keep-sites-active.py`; `test-webdriver-back-forward-cache-memory-pressure.py` also checks a
  window with a single tab.

## 2026.48.143 – 2026-12-02

### Settings: clearer layout and shorter texts
- Every category of the settings has a colored symbol, in the sidebar and beside its title; section headings take a
  touch of the same color. The settings of a section sit in rounded boxes, in light and dark mode.
- Descriptions are cut to one short line. Background details, such as which tabs the memory saver keeps loaded or what
  Google Safe Browsing sends, wait behind "Mehr erfahren"; the settings search opens them when it finds a match there.
- All dropdowns and text fields in the settings rows have the same width and line up at the right edge; long option
  texts are shorter ("Ausgewogen (nach 1 Std.)" instead of a whole sentence). In narrow windows the control moves under
  its text instead of squeezing it into a narrow column.
- The narrow layout no longer leaves a large gap between the category bar and the settings.

### Back/forward cache and memory
- The back/forward cache now works in normal windows. Before, a page was only kept when no request of it was left,
  but a request that had delivered its whole response still counted as running, and so did the browser's own
  `/favicon.ico` request when the site answered with an error page (its body was never read). Practically every page
  thus loaded again on going back. Requests that are done no longer count, and the error page of a missing favicon
  is read to its end.
- A page back from the back/forward cache now shows where it was left. Before, it came back scrolled to the top, as
  the scroll position stayed with the pages shown since; it is now restored from its history entry.
- When memory runs short (see the memory saver), the browser lets go of the pages that all tabs keep for going back
  and forward before it unloads tabs, as they only save a reload.
- A page that removed many boxes at once, such as one that replaced a large part of itself, no longer keeps the room
  for the list of removed boxes for the rest of its life.
- New test `test-webdriver-back-forward-cache-memory-pressure.py`.
- Analysis of the memory of very large pages (heaptrack, 99 000 elements): the layout and paint data of the engine
  take about 2 to 5 KB per box, spread over many structures (layout cache per block, fragments, paint columns, text
  shaping); there is no single leak or cache to blame. About a seventh of what the process shows is memory that is
  already free and that the system takes back as soon as it needs it (MADV_FREE).

## 2026.48.142 – 2026-12-02

### Content blocker: uBlock Origin lists, scriptlets and procedural filters
- The lists of uBlock Origin are available as built-in lists: Werbung (ads), Privatsphäre (privacy), Badware-Risiken,
  Reparaturen (unbreak) and Schnellkorrekturen (quick fixes) are on wherever EasyList is on, including existing
  profiles; Belästigungen (annoyances) and Cookie-Hinweise (cookie notices) can be turned on in the settings. The
  welcome page turns them on together with EasyList and EasyPrivacy.
- Scriptlets: `##+js(...)` rules now run before the page's own scripts, in every frame, inside a function of their own
  so that the page sees no new globals. The scriptlets are written for Dumango and follow the names and arguments of
  uBlock Origin's: `set-constant`, `abort-on-property-read`/`-write`, `abort-current-script`, `abort-on-stack-trace`,
  `prevent-addEventListener`, `no-setTimeout-if`, `no-setInterval-if`, `adjust-setTimeout`/`-setInterval`,
  `no-fetch-if`, `no-xhr-if`, `json-prune`, `set-local-storage-item`, `set-session-storage-item`, `set-cookie`,
  `remove-cookie`, `remove-attr`, `remove-class`, `set-attr`, `remove-node-text`, `prevent-window-open`,
  `href-sanitizer`, `nowebrtc`, `noeval`, `noeval-if` and the FuckAdBlock defuser, with their aliases. This defuses
  sites that show ads again once they notice blocked ones, such as welt.de. Scriptlets that may write arbitrary values
  (`trusted-*`) are not run; rule arguments are never run as code. `#@#+js()` exceptions apply.
- Procedural cosmetic filters: `:has-text()` (also `:-abp-contains()`), `:upward()` (also `:nth-ancestor()`),
  `:matches-attr()`, `:matches-css()` (also `-before`, `-after`), `:matches-path()`, `:min-text-length()`,
  `:-abp-has()`/`:if()` and `:xpath()`, and the actions `:remove()`, `:remove-attr()`, `:remove-class()` and
  `:style()` on such selectors, now apply as the page loads and as it changes, at most every 100 ms. Before, such rules
  went into the style sheet as invalid CSS and did nothing. Plain CSS rules stay in the style sheet; rules with
  operators that are not supported (`:others()`, `:if-not()`, `:matches-media()`) are left out.
- `!#if`/`!#else`/`!#endif` blocks of filter lists are evaluated, so branches for other browsers no longer load. The
  index of the lists is rebuilt once after the update.
- Fixed: a browser started headless or by WebDriver with filter lists but without a built index of them crashed at
  startup.

### Content blocker: block an element from the context menu
- "Element blockieren…" in the context menu of web pages (with the content blocker on) offers the element under the
  cursor and up to seven elements around it, each with a selector, its size and how many elements on the page it
  matches. The chosen one is marked on the page; the rule (`site##selector`, for the site without `www.`) can be edited
  before it is saved to the own filters in the settings, where it can be changed or deleted later. It applies at once.
- Selectors leave out ids and classes that look generated (long runs of digits, very long names); embedded content is
  matched by its source without the query; elements without a name of their own are found by their place under the
  nearest ancestor that has one.

### New tab
- The favorite tiles and the search box now sit at the top of the new tab, as in Brave: in a window wide enough for
  the clock beside them, the tiles start on the line of the clock and the gear, whatever the height of the window.
  Before, they began below the clock and some way further down, which left a large empty space above them on big
  screens. In narrower windows the clock stays above the tiles, and the cards at the bottom keep a gap to the search
  box. With the clock hidden, the tiles start at the top from a window width of 840 px, and the gear stays in the
  right corner (before, it moved to the left).
- The favorites stay in one row instead of wrapping into a second one: up to six tiles are visible, the others are
  reached by scrolling the row sideways, with the mouse wheel, the touchpad, the arrow keys or the round arrow buttons
  left and right of the row, which show only while there is more in their direction. Dragging a favorite near the
  end of the row scrolls it on.

### Memory saver
- Hidden tabs are now unloaded in four levels as in Chrome and Brave (Einstellungen → Tabs und Speicher →
  "Speichersparmodus"): off, moderate (after 4 hours hidden), balanced (after 1 hour and as soon as memory runs short,
  the default) and maximum (after 15 minutes and when memory runs short). Before, there was only a time (2 hours by
  default), and the browser only unloaded tabs for lack of memory once almost nothing was left (below 1 GB). The old
  time setting is taken over into the closest level, and is still written for older versions.
- While memory only runs short, the browser unloads only tabs whose process then exits, as only that gives memory
  back. When memory is about to run out, it unloads tabs at every level, as before.
- Linux now reports memory as short once less than 15 % (600 MB to 4 GB) is available. On Windows the browser now
  detects low memory at all (GlobalMemoryStatusEx); before, it only unloaded tabs after a time there.
- The preview of an unloaded tab shows how much memory unloading freed, and after reloading a bar with a button to the
  settings says that the memory saver had unloaded the tab.
- The preview of a tab that has not loaded yet (unloaded, or restored from the last session) no longer asks for the
  memory of processes it does not have, which could end the browser when the mouse went over such a tab.
- New tests `test-webdriver-tab-discard.py` (a hidden tab is unloaded, its process exits, a tab with unsaved input
  stays loaded) and `TestMemorySaverSettings`.

## 2026.48.141 – 2026-12-01

### Security keys (YubiKey)
- While a site asks a security key, a window "Sicherheitsschlüssel verwenden" now says to plug in and touch the key,
  as in Chrome and Firefox, with "Abbrechen" to stop the request. Before, nothing showed: the key waited for a touch
  while the site only showed its spinner, so signing in with a YubiKey looked as if it did not start. The window
  closes by itself once the key has answered.
- Without a key plugged in, the browser now waits up to a minute for one instead of failing at once. "Abbrechen"
  stops a key that waits for a touch right away (libfido2 `fido_dev_cancel`), so the next attempt finds the key free.
- A key with a PIN is now asked with it when the site prefers the user verified (`userVerification: "preferred"`,
  the default), as Chrome and Brave do. Before, the browser left the PIN out, the key signed without user
  verification, and servers that insist on it, such as those built with SimpleWebAuthn, turned the sign-in and the
  registration of a YubiKey away, while both worked in Brave.
- A key that times out waiting for a touch now ends the request as timed out; unknown libfido2 answers are logged.
  On Windows the system's own WebAuthn dialog keeps doing this.

## 2026.48.140 – 2026-12-01

### Google sign-in and Cloudflare Turnstile
- Google's sign-in ("Dieser Browser oder diese App ist möglicherweise nicht sicher") and Cloudflare Turnstile turned the
  browser away: both check whether a browser that names only Chrome in its User-Agent behaves like Chrome, and ours
  does not. Towards the sites `google.com` and `cloudflare.com` (also in a Turnstile frame on another site) the
  User-Agent now names Ladybird too, after the Chrome part, and the Client Hints follow it. Every other site still sees
  the browser as Chrome, so bahn.de and others warn of no untested browser. The site-compatibility list
  (`WebCompat.json`) knows the new transformation `show_Ladybird` for this.
- A service worker that answers a request from another origin without CORS with the opaque response of its own
  `fetch()`, as most offline caches do, broke classic scripts and the like from other origins: the page got the
  filtered response with status 0 and no body, and the script failed to load. Turnstile's script on sites with such a
  worker never ran, so the check did not even appear. The worker's answer now reaches the page as the response it is,
  with its internal response, as without a worker; the page still cannot read an opaque response.

### Saved sign-ins under a field
- The list of saved sign-ins, addresses or a strong password below a field no longer takes the keyboard: typing goes on
  into the field and closes the list, the arrow keys and Enter choose from it, and Escape closes it, as in Chrome and
  Firefox. Before, one could only type after closing the list with the mouse.

## 2026.48.139 – 2026-12-01

### Extensions: background page, popup and tabs API
- An extension's pages and files live at `dumango-extension://<id>/`, an origin of their own that counts as secure, as
  `chrome-extension://` does in Chrome. Only the browser reads the files: the extension's own pages may load all of
  them, web pages only those the manifest makes web accessible (in version 3 only for the sites it names). The
  extension's content security policy applies, by default `script-src 'self' 'wasm-unsafe-eval'; object-src 'self'`.
- The background page of an enabled extension (`background.page`, `background.scripts`, or `background.service_worker`
  run in a page) starts with the browser in a hidden page with a process of its own, stops when the extension is
  disabled or removed, and restarts after an update. It gets `runtime.onInstalled` after the installation and
  `runtime.onStartup` otherwise.
- Extensions with a toolbar button show it right of the address field, with the extension's icon, title and badge
  (also per tab). Pressing it opens the extension's popup under the button, a page of the extension in a view of its
  own, or tells the background page through `action.onClicked`. Private windows show no extension buttons.
- The extension's pages get the whole API in their own realm before their scripts run: `runtime` with `sendMessage`,
  `onMessage`, `connect` and ports in both directions, `getURL`, `getManifest`, `openOptionsPage`, `getPlatformInfo`;
  `storage` (`local`, `sync`, `session`, `onChanged`); `i18n` with German messages and those of the default locale for
  the rest; `tabs` (`query`, `get`, `getCurrent`, `create`, `update`, `remove`, `reload`, `duplicate`, `sendMessage`,
  `connect`, `executeScript`, `insertCSS`, `onCreated`, `onUpdated`, `onRemoved`, `onActivated`); `windows`;
  `scripting.executeScript` and `insertCSS`; `action`/`browserAction` (badge, title, icon, popup); `alarms`;
  `permissions`; `webNavigation` (`getFrame`, `getAllFrames`, `onCommitted`, `onCompleted`); `management.getSelf`. APIs
  the browser does not have yet (context menus, commands, notifications, idle, webRequest, privacy and others) answer
  harmlessly, so extensions that use them keep running.
- Messages and ports go from content scripts to the extension's pages and back, and from the pages to the content
  scripts of a tab or one of its frames; a content script that messages while the background page is still starting
  waits for it. A port closes for the other side when a page goes away, such as a closed popup.
- Pages of the extension reach the hosts it has permission for without CORS, as in other browsers.
- Security: the browser checks every call against the frame it comes from: content scripts get only `runtime`,
  `storage` and `i18n`, and only in frames their extension runs in or injected scripts into; the full API answers only
  pages of the extension itself, in a process that has only ever hosted that extension. Scripts go into a tab only with
  permission for its site, or with `activeTab` into the active tab. Tab URLs and titles reach only extensions with the
  `tabs` permission or permission for the site.
- A process that has hosted a page of an extension hosts nothing else but that extension's pages, and an extension's
  pages never go to a process that has hosted another site.
- Tested with the Firefox packages of Dark Reader (pages turn dark, the popup shows its settings) and Bitwarden (popup,
  introduction and login up to the master password, which reaches the Bitwarden server). New tests cover the background
  page, messages and ports, the tabs API, injected scripts, CORS, the content security policy, web accessible files
  and the toolbar button with badge and popup.
- Windows: the same code runs there; the extension buttons and the popup are part of the Qt interface.

### Service workers
- Navigation preload: `registration.navigationPreload` (`enable()`, `disable()`, `setHeaderValue()`, `getState()`)
  works in pages and in the worker itself. While the worker starts, a page load of its scope goes to the network at the
  same time, with the `Service-Worker-Navigation-Preload` header, and the worker gets the response as
  `event.preloadResponse`. A page load the worker does not answer takes that response, so the server is asked once,
  not twice. The state is kept with the registration in the profile; a header value with line breaks or other invalid
  bytes is rejected with a TypeError.

### Sync between devices (end-to-end encrypted)
- Settings → Synchronisierung keeps bookmarks, passwords, settings and the reading list in sync between the user's
  devices, without an account and without any Dumango server. The place is either a folder (for Syncthing, a Nextcloud
  or ownCloud client, a network share or a USB stick) or a WebDAV server (Nextcloud, ownCloud, a NAS); WebDAV only over
  HTTPS, except for a server on the same computer.
- Everything is encrypted on the device before it leaves it: a random 256-bit sync key seals every device's file with
  AES-256-GCM (zlib-compressed first); the sync key itself lies in `DumangoSync/sync.json` sealed with a key that the
  sync password derives with Argon2id (RFC 9106: 64 MiB, 3 passes, 4 lanes). The sync password is stored nowhere. The
  folder or server only sees `sync.json` and one opaque `devices/<random id>.dsync` per device; device names, sites,
  user names and passwords are inside the encrypted files.
- Every device writes only its own file and reads the others', so files never conflict, also not in a folder that
  another program syncs (files are written to a temporary name and then moved). Each bookmark, folder, password,
  setting and article is merged on its own, the newest change winning; removals reach the other devices and are
  remembered for 180 days. A device that joins does not overrule the others with its defaults: at its first sync its
  items count with the time they were made. The same bookmark that two devices had before they joined is kept once.
- On this device the sync key and the WebDAV password are sealed with the key of the saved passwords (system keystore
  or master password); while the passwords are locked, the sync waits. The local sync state only keeps keyed digests
  of the items, never passwords. A WebDAV server's unchanged files are not downloaded again (ETag), and a device's file
  is only uploaded when its content changed.
- Before a sync changes anything on the device, it copies `Bookmarks.json`, `Settings.json`, `Passwords.json` (still
  sealed) and `ReadingList.json` to `SyncBackups/` in the profile (the last ten are kept). Turning the sync off deletes
  nothing, neither on the device nor at the sync's place. Bookmarks are only replaced if they did not change while the
  sync ran.
- Synced settings are an allowlist (appearance, search engine, content blockers, languages, tabs, new tab, site
  permissions defaults, banking list and the like); window, time zone, DNS, update and password-lock settings stay per
  device. Passkeys, history, cookies and open tabs are not synced. Syncs run at start (after 15 s), every 5, 15, 60 or
  240 minutes, or only by hand. The banking window never syncs.
- `TestSync` covers merging, removals, first sync, the key and the sealed files, bookmark trees, the folder transport
  and taking over passwords and articles. `test-webdriver-sync.py` lets two profiles sync through a folder and,
  with `--webdav`, through a WebDAV server (tested against a local Apache mod_dav): bookmarks, settings, passwords
  and a removed password reach the other profile, a wrong sync password is refused, a backup is made, and no file at
  the sync's place holds a password, site, title or device name in plain text.
- Windows uses the same code (no Linux-only calls), but was not built or tested on Windows yet.

## 2026.48.138 – 2026-12-01

### Faster long pages and tables
- While its parser still adds to a page, the page is laid out again at most four times a second after it first shows,
  instead of after every piece that arrives, which took time growing with the square of the page's length. A table of
  20 000 rows reaches DOMContentLoaded after 1.4 s instead of 11.4 s.
- The overflow of boxes no longer makes each box look through all children of its holder, such as every row of a
  table: the children are grouped by containing block once per fragment. The same table is fully laid out after 3.7 s
  instead of 11.2 s, now in time linear in its rows. Measured locally with a test profile; nothing about security,
  sandboxing or site isolation changes. All 20 479 LibWeb tests pass.

### Video in calls
- A camera or screen track added to an `RTCPeerConnection` is sent as VP8 (libvpx, real-time speed, at most 15 frames
  a second, 700 kbit/s up to 640 × 480, a keyframe at the start and every 3 s), and the video of the other side,
  VP8 or VP9, is put together from its RTP packets, decoded in the page's sandboxed process and shown by the receiver's
  track in a `<video>`. Other codecs (H.264, AV1) still show no picture.
- The new tab's call card starts Jitsi calls with video: the camera is off at the start and can be turned on in the
  call, which asks for the camera permission. `test-webdriver-camera.py` sends the test camera through two connections
  in one page and checks the decoded picture.
- Builds need libvpx (`libvpx-devel`, `libvpx-dev`); without it calls stay audio-only.

### Camera and screen sharing
- `navigator.mediaDevices.getUserMedia({ video })` opens a camera: the browser process captures through Qt Multimedia
  (V4L2 on Linux, Media Foundation on Windows) and passes each frame in shared memory to the page, whose
  renderer never touches a device. A `<video>` with the stream as `srcObject` shows the frames, `videoWidth`/`Height`
  and `resize` follow the camera, and `deviceId`, size and frame rate constraints pick the camera and its format
  (at most 1920 × 1080, frames beyond the wanted rate are skipped). `enumerateDevices()` lists the cameras, by name only
  once the site may film, and by an id derived from the site and the device, so no system path reaches a page.
- A new "camera" permission works like the microphone's: prompt per site ("deine Kamera verwenden"), Allow / Allow once
  / Block, site settings, global switch and exceptions in Settings → Permissions, Permissions API and Permissions
  Policy `camera`. In private windows and on banking sites an "Allow" lasts only for the visit. Taking the permission
  away, closing the tab or stopping the last track turns the camera off; the browser checks the permission itself on
  every start. Tab and address bar show a camera symbol while a page films.
- `getDisplayMedia()` shares a screen: only after a click or key press (checked by the browser process too), every
  time with a question. On Wayland the desktop portal lets the user pick a screen or window (PipeWire); on X11 and
  Windows the browser's own dialog names the site and lets the user pick the screen. Permissions Policy
  `display-capture`, a separate "Bildschirm wird geteilt" symbol in tab and address bar.
- For automated tests on machines without a camera, `DUMANGO_FAKE_CAMERA=1` adds a test camera that draws a moving
  pattern; `test-webdriver-camera.py` covers permission, frames, ids, revocation and the gesture rule.
- Not yet: audio of a shared screen, cameras that only libcamera reaches (some new laptop cameras) without a V4L2
  node. Windows is built on the same Qt path but untested.

### Update
- The grey card "Dumango Browser wurde aktualisiert" is gone: also after an update of the system's software management,
  the browser asks to restart in the modern "Update installiert" dialog only.

### Tab groups
- A tab's context menu has "Zu neuer Gruppe hinzufügen" right in it, as in Brave; "Zu Gruppe hinzufügen" lists the
  existing groups and shows only when there is one to join.

## 2026.48.137 – 2026-12-01

### Tab groups
- "Zu Gruppe hinzufügen" in a tab's context menu works for pinned tabs too: as in Chrome and Brave, the tab is unpinned
  and joins the group, instead of the entry being greyed out.

### Update with one click
- After an update the browser installed itself, only its "Update installiert" dialog asks to restart; the card in the
  window that a system update shows no longer appears beside it.

### Banking sites
- Amazon Pay's own pages in more countries (pay.amazon.co.uk, .fr, .it, .es, .at, payments.amazon.de/.com) count as
  payment services. Shops themselves, such as Amazon, eBay, Otto or Zalando, deliberately do not: they would ask on every
  visit, and the banking window would keep their carts and recommendations apart. The test checks that they are left
  alone.

## 2026.48.136 – 2026-12-01

### Font size of the browser's own interface
- Tabs, address field, bookmarks bar, menus, context menus, pop-ups and dialogs follow the size of the system's UI
  font, as Brave and Chromium do, instead of a fixed 13 px: with GNOME's default Adwaita Sans 11 that is about 15 px,
  with Segoe UI 9 pt on Windows 12 px, and the desktop's text scaling counts too. Sizes stay between 85 % and 150 % of
  the design size, and high-density displays scale as before. The family was the system font already.

### Bookmarks
- A bookmark of the bookmarks bar, of its folders or of the bookmarks menu opens in a new tab in front, so that the
  page the user is on stays; an empty tab such as the new tab page takes it itself. Middle click and Ctrl+click still
  open it in a tab behind with Shift.

### Cookies sealed on the disk
- The values of cookies, which keep the user signed in to websites, are sealed in the profile's database with
  AES-256-GCM. The key is the profile's own, kept in the system keystore (a 0600 file without one) and never behind the
  master password, so that sites stay signed in from the start. Values written by earlier versions are sealed the first
  time they are read; nothing is lost. A value whose key is missing stays untouched in the database and comes back with
  the key. Private windows and the banking window keep cookies in memory only, as before.

### Banking sites
- The shipped list knows more banks and payment services (among them Stripe Checkout, Google Pay, giropay, Sofort,
  paysafecard, Wero, LBBW/BW-Bank, Naspa, Union Investment, DWS) and, new, patterns of registrable domains such as
  `sparkasse-*.de`, `*-volksbank.de`, `vrbank-*.de` or `psd-*.de` that catch the hundreds of regional savings and
  cooperative banks. A site that only matches a pattern "sieht nach einer Bank aus", and the dialog asks to check the
  address, as a look-alike can match too. The list now has 138 sites and 19 patterns, also crypto exchanges (Coinbase,
  Kraken, Bitpanda, Binance, Bitvavo), Adyen, Mollie, paydirekt, Amazon Pay, Erste/George, UniCredit and the tax portal
  ELSTER. A test checks 60 German, Austrian and Swiss banks, payment services and portals, and five ordinary sites.

## 2026.48.135 – 2026-12-01

### New tab: most visited
- A switch above the tiles chooses, like Brave, between "Favoriten" and "Häufig besucht": the twelve sites visited most,
  counted per site from the latest 1000 entries of the local history (never from private windows, nothing leaves the
  computer). A "+" pins one as a favorite. The choice is kept, and hiding the favorites hides the switch too.

## 2026.48.134 – 2026-12-01

### Banking sites in a normal window
- An address the user types of a bank or payment service (the shipped list of banks, savings banks, brokers and
  payment services, and the user's own banks of the banking window; nothing is looked up on the network) asks before
  anything of it loads: "Im Banking-Fenster öffnen" (default), "Hier fortfahren" or "Nicht mehr fragen für diese
  Seite", in the browser's rounded dialog.
- The address field of a normal window that shows such a site turns a quiet red, as for the browser's settings, with
  a tooltip pointing to the banking window. Not on Windows yet, where the banking window waits for the renderer sandbox.

### New tab favorites like Brave
- Up to 12 favorites in two rows of six; with twelve, "Hinzufügen" makes way until one is removed. Favorites saved
  before stay in the settings.
- Drag a favorite with the mouse to move it: the others make room as it passes, the new order is kept, and a drag never
  opens the site.
- A pencil on each favorite edits its address and name. Names that come from the address leave out "www.".

### Update dialog
- "Suche nach Updates…" shows a softly turning ring in the accent color while it searches; with reduced motion, three
  dots stand still instead.

## 2026.48.133 – 2026-12-01

### Update check
- The check no longer fails when Codeberg is slow: Codeberg's raw address at times answers only after 30 to 40 seconds
  or with 504, and the check gave up after 10 seconds. It now tries three of Codeberg's addresses for the signed release
  list one after another (raw, media and the API), 12 seconds each, the signature too; the Ed25519 signature makes each
  of them as trustworthy as the first.
- Settings → "Browser-Update" (new): the installed version, "Jetzt nach Updates suchen", when the browser last looked,
  and how often it looks by itself: stündlich, alle 4 Stunden (default), täglich, alle 2 Tage, wöchentlich or aus. The
  time of the last check survives restarts; each run adds a random delay of up to a tenth of the interval (at most 30
  minutes), so that browsers that started together do not ask at the same moment.
- A new version that an automatic check finds opens the update dialog the first time in a run; later reminders of it
  are the quiet card in the window.

### Sandbox
- Release builds ignore `LADYBIRD_SANDBOX_DEBUG`: no environment variable changes how their helper processes are
  confined (it traded Landlock for the file broker and logged refusals). Like `--disable-sandbox`, which release builds
  do not have at all, it exists only in builds configured with `LADYBIRD_ALLOW_SANDBOX_DISABLE` (Debug and sanitizers).

## 2026.48.132 – 2026-12-01

- Release to test the one-click update from 2026.48.131; no further changes.

## 2026.48.131 – 2026-12-01 (all changes since Dumango 1.0)

### Update with one click (Linux, RPM)
- When the signed release list names an RPM of a new version for the installed Fedora version and architecture, "Nach
  Updates suchen" offers "Jetzt installieren": the browser downloads the package from the repository's own release
  into a directory only the user can read, checks its size and SHA-256 against the signed list (Ed25519), installs it
  with `pkexec rpm -U` behind one password prompt and then offers "Neu starten", which reopens windows and tabs. A
  package that does not match is deleted and nothing is installed. Cancelling stops the download.
- `Meta/sign_releases.py --release <version> --package <rpm>` adds such a package with its size and SHA-256 to the list.
- Releases are published on Codeberg (https://codeberg.org/msdong/Dumango_Browser/releases) with the signed RPM, its
  `.asc` signature and `.sha256` checksum; the signed release list names the RPM for Fedora 45 (x86_64). Versions up
  to 2026.48.130 see the release as an update to install with the system's software management.
- Windows follows with the Windows build.

### New tab
- The three widgets at the bottom spread over the width again: Statistiken on the left, Anruf in the middle, Wetter
  on the right. The statistics widget is as wide as its labels need, each on one line.

### WebAuthn
- `PublicKeyCredential.getClientCapabilities()` (WebAuthn Level 3) tells a site what the browser's passkeys can do:
  passkeys the browser keeps and the user unlocks, the FIDO AppID extension and conditional mediation.
- Passkeys in the autofill (conditional mediation): a site that asks with `mediation: "conditional"` gets no prompt;
  the user sees the site's passkeys in the dropdown of a field whose autocomplete has the `webauthn` token, beside the
  saved passwords, and an entry for a passkey on a security key. The passkey picked there is confirmed in the browser's
  passkey prompt as before. A prompt the page asks for itself ends the waiting request with AbortError.
  `PublicKeyCredential.isConditionalMediationAvailable()` is true.

### Address field menu
- The address field's context menu is the browser's own: Rückgängig, Wiederherstellen, Ausschneiden, Kopieren,
  Einfügen, Einfügen und öffnen, Löschen, Alles auswählen and, new, "Adresse kopieren", which copies the whole address
  even where the field shows it shortened. Each entry has a quiet outline icon in the style of the toolbar's, with its
  keyboard shortcut beside it.

### Dialogs
- The browser's own dialogs that draw their own title bar, such as the update dialog, have rounded corners (14 px) and
  a fine border, painted with antialiasing.

### Banking window and private windows hardened
- The banking window keeps no cookies of a site embedded in another page at all, not even partitioned ones: a bank's
  own pages need none, and a third party gets nothing there to recognize the user by.
- The banking window runs no extensions, and refuses to install one.
- Private windows load pages only over HTTPS, as the banking window does; a site without HTTPS gets the HTTPS-Only page
  that offers to load it unencrypted once.

### "Seite funktioniert nicht"
- The menu item "Seite funktioniert nicht…" (help menu and the page's context menu) takes a description and a screenshot
  and saves them on this computer with the address, the errors and warnings the page's console output lately, the
  layout and painting information and the browser's configuration, in a folder of its own in the downloads. Nothing is
  sent; "Auf Codeberg melden…" remains as a separate choice.
- The report's remaining English texts ("Selected area", "See everything", "Retake" and the messages of reports and
  crash reports) are German.

### IndexedDB across tabs
- Read/write transactions of two tabs on the same IndexedDB database now wait for each other, as the standard's
  transaction scheduling requires. Before, they only waited within one tab, so two tabs of a web app could change the
  same data at the same moment. Web apps such as Gmail coordinate their tabs this way; with Gmail open in several tabs,
  a deleted message could stay "pending", the page asked "Diese Seite verlassen?", and the message came back after a
  reload.

### Web compatibility and tab processes
- The browser identifies itself to websites like Chrome by default, as Brave does: the User-Agent string no longer
  names Ladybird, so libraries such as bowser no longer report an unknown engine (bahn.de warned of an "untested
  browser"), and the browser blends in with the many Chromes. Settings → Advanced → "Als Ladybird zu erkennen geben"
  brings the old string back. The Client Hints headers and `navigator.userAgentData` share one brand list.
- `navigator.userAgentData` (User-Agent Client Hints), as Chrome has it, while the browser reports itself as Chrome:
  brands, mobile and platform, and `getHighEntropyValues()` with the values Chrome reports since its User-Agent
  reduction. Everything follows from the User-Agent string, which is frozen per platform, so a page learns nothing
  more about the device.
- `screen` is an EventTarget, as the Window Management standard and other browsers have it, so a page can listen for
  its `change` event. Gmail checks this and logged a warning about its environment in every tab without it.
- "Tabs einen Prozess teilen lassen" → "Nie" is marked experimental: tabs of one web app in separate processes do not
  yet keep their IndexedDB data in step with each other, so changes can be lost. The default "Gleiche Subdomain" keeps
  such tabs in one process, and different websites never share a process.
- `DUMANGO_NETLOG_BODIES=<part of a path>` also logs the bodies of the matching requests, such as a site's error reports.

### Call card: room password and lobby
- The call card takes an optional room password. meet.jit.si lets only a room's moderator set a password, and one
  becomes moderator there by signing in as the host with Google or GitHub; once that is done in the call's tab, the
  browser sets the password and turns the lobby on (lib-jitsi-meet's `lock()` and `enableLobby()`), again after the
  reload that signing in causes. The invitation mail never contains the password, which "Passwort kopieren" copies for
  sending it separately.

### Diagnostics
- With the environment variable `DUMANGO_NETLOG` set to a file, the browser logs every request of its tabs: method,
  address with the names of the query's parameters but not their values, whether it was a navigation, the cache
  headers, and whether the answer came from the network, the disk cache or a revalidation. Nothing leaves the computer.
- When a page asks "Diese Seite verlassen?", the requests it still waits for go to the browser's log.

### New tab cards
- Statistics, call and weather are now small, quiet widgets at the bottom left: translucent and compact, with a small
  title and an icon in the colour of the text, the numbers large and everything else low in contrast and short.
- Statistics, call and weather have a modern design: each card has a coloured badge with its icon, a clear title and
  its actions in one row, a soft glass look with depth that lifts slightly under the mouse (not with reduced motion),
  and its notes at the foot. The statistics stand in fields of their own, the weather shows its temperature large with
  the details as chips, and the call card has the room name and "Starten" in one row. All three stay the same size.
- The weather shows "Gefühlt 0°" instead of "-0°" for a value just below zero.

### Service workers always fresh
- A service worker that answers a page or a request from its cache with a response the server marked `no-store`
  (and, for pages, `no-cache` or a reload by the user) no longer shows content that is out of date, such as a web mail
  inbox with messages that were deleted: the browser asks the network, and uses the worker's answer only while the
  network cannot be reached, so offline apps keep working.
- The worker that serves a reload is no longer stopped the moment its page goes: it gets 10 seconds to finish, so the
  responses it writes to its cache are kept. Before, a site's cache could stay at an old state for good.
- New worker scripts come by themselves: a page the worker controls checks for an update as it loads (at most every
  10 seconds), as the standard asks; before, a site's worker stayed at its first version until it was removed.
- A request that a worker was still answering when a new worker took over goes to the network instead of waiting
  forever.
- The fetch event's request carries the cache mode of the page's request, so a reload revalidates through the worker.
- Cache Storage has a quota of 1 GB per site (QuotaExceededError beyond), and cache entries that no cache lists
  anymore, which pages and workers writing at the same moment could leave, are removed from the profile.

### Deleting site data takes effect at once
- Deleting a site's data, or the data of all sites under "Browserdaten löschen", stops the site's running service
  workers and forgets their registrations and caches in open tabs at once; before, the worker kept answering from the
  deleted cache until the browser was restarted.

### "Diese Seite verlassen?" only after real interaction
- A modifier key on its own (Ctrl, Shift, Alt, AltGr, Meta) and the browser's shortcuts (F5, F6, F11, F12, Ctrl+R,
  Ctrl+L, Ctrl+T, Ctrl+W, Ctrl+N, Alt+Left/Right) no longer count as interaction with the page, so pressing Ctrl+R
  does not let a site ask whether to leave it.

### Update check
- "Nach Updates suchen" shows at once that it is looking, with a moving bar, and the result takes its place. It gives
  up after 10 seconds instead of 30 and says that the update server did not answer. The list it asks for is a signed
  file of a few kilobytes; a slow answer comes from the server, as Codeberg was slow and failing today.

### Extensions (groundwork)
- The browser reads extensions in the formats of Firefox (.xpi) and Chrome (.zip, .crx): it unpacks the archive
  itself, checks every file's checksum, refuses paths that would leave the extension's folder and archives that unpack
  to more than 256 MB, and reads the manifest (versions 2 and 3) with its content scripts, background worker, popup,
  options page, permissions, icon and German texts where the extension has them. Installed extensions are kept in the
  profile with their state; Firefox's Dark Reader and Bitwarden are read correctly.
- Settings → General → Extensions installs an extension from a file after showing in plain words what it may do,
  such as reading and changing the content of all websites, and turns extensions on and off or removes them.
- Content scripts and their styles run in the pages they are meant for, at document_start, document_end or
  document_idle, each extension in a world of its own that shares the page's DOM but none of its JavaScript: the page
  cannot see or change what the extension defines. They get `chrome`/`browser` with `runtime.id`, `getURL`,
  `getManifest`, `i18n` (German messages where there are some) and `storage.local`, `sync` and `session` with
  `onChanged` (10 MB unless the extension asks for more). A page process may only speak for an extension whose scripts
  run in one of its documents; private windows run no extensions. Background pages, messages between the parts, tabs
  and the popup follow.

### Packaging
- `Meta/dumango.py package --install` replaces an installed package of the same version, so installing a development
  build asks for the password only once.

### Call card in the new tab
- The new tab has a card "Anruf starten" that opens a voice call with chat in Jitsi Meet (meet.jit.si) in a new tab,
  in a room with a random name of 80 bits, so only people who get the link can join; no account is needed. The camera
  stays off, as the browser does not support it yet. The card can be hidden in the new tab's settings.
- A room of one's own: the card takes a room name, or an invitation link of meet.jit.si to join that room. After the
  start it shows the invitation link with "Link kopieren" and "Per E-Mail einladen".
- Statistics, call and weather are three cards of the same size in the new tab; the statistics' labels wrap where a
  card is narrow, instead of running out of it.
- The new tab loads the logos of the built-in search engines again; their module was looked for at a wrong address.

### Push subscriptions
- Websites can subscribe to push messages through `registration.pushManager`: `subscribe()`, `getSubscription()`,
  `permissionState()` and `PushManager.supportedContentEncodings` (`aes128gcm`), with `PushSubscription` giving the
  endpoint, the keys and `toJSON()` for the website's server, and `unsubscribe()`. Subscribing needs the notification
  permission and `userVisibleOnly: true`; the server key is checked to be a P-256 public key.
- The browser keeps one connection to Mozilla's push service (autopush), only while there are subscriptions and only
  if automatic connections are allowed under Privacy. It answers pings, reconnects with growing waits up to ten
  minutes, acknowledges each message and decrypts it with the subscription's keys. The subscriptions and their private
  keys are stored encrypted in the profile, with a key in the system keystore or a file only the user can read.
- The UI process answers only for a document it hosts and only about a scope of the document's own origin, so a
  renderer cannot read or change another website's subscription. At most 100 subscriptions. Browsers run by tests or
  WebDriver never contact the push service.
- A push message reaches the website's service worker as a `push` event with its data (`PushEvent`,
  `PushMessageData` with `text()`, `json()`, `arrayBuffer()`, `bytes()` and `blob()`), through a page of the website
  that is open in a tab or app window. In the service worker, `self.registration` is available and
  `registration.showNotification()` shows the notification through that page, with the website's notification
  permission checked again by the page and by the browser.
- Without an open page of the website, the browser starts a hidden host for the message: an empty document of the
  website's origin in a process of its own, which loads nothing from the website and runs no page script, only the
  service worker. It closes 30 seconds after the last message, and its process ends with it. A click on a notification it showed opens the website
  in a new tab.
- Settings → General → Push messages lists the websites with a push subscription and removes one with a click. A
  website whose notification permission is revoked or reset loses its subscription at once. Each website gets at
  most 120 messages an hour; more are acknowledged and dropped.
- A click on a notification of a service worker reaches the worker as a `notificationclick` event, with the
  notification's title, body, tag and `data`, and the worker may open a window with `clients.openWindow()` while it
  handles the click. The browser opens it only for a click the user just made, and only for a web address. A worker
  that opens nothing gets the usual click: its page comes into focus, or the website opens.
- A switch "Push-Nachrichten erlauben" there turns push messages off for all websites: the browser then does not
  connect to the push service and no website can subscribe; existing subscriptions are kept and resume when it is
  turned on again.

### Notifications from a service worker's registration
- Pages can show notifications through their service worker's registration, `registration.showNotification()`, as
  web apps do for reminders and messages. It needs the notification permission, like `new Notification()`, and
  rejects without it; `getNotifications()` answers with an empty list for now. Showing them from inside the service
  worker follows with Web Push.

### Groundwork for Web Push
- The browser can make the keys of a push subscription (P-256 and an authentication secret) and decrypt push messages
  as RFC 8291 and RFC 8188 describe, checked against the example of the RFC. The connection to the push service, the
  PushManager interface and the push event follow in the next steps.

### Websites as apps
- A page that names a web app manifest shows a button in the address bar to install it as an app. The browser reads
  the manifest and the app's icon itself, without cookies, and keeps the app in the profile.
- An installed app opens at once in a window of its own: no tabs, no address bar and no bookmarks bar, with the
  system's title bar showing the app's name and its icon. A link the user follows out of the app's scope opens in a
  browser window, and the app stays on its page; a page the app opens in a new tab goes to the browser as well. App
  windows stay out of the restored session.
- On Linux, the app gets an entry in the application menu, which starts it in its window, also while the browser is
  not running. "Installierte Apps" under Allgemein in the settings lists the apps, opens them and uninstalls them
  together with their menu entry. On Windows, the Start menu entry is still to come; there the app opens from the
  settings.
- A private or banking window installs no apps.

### Groundwork for installing websites as apps
- Pages in a secure context that name a web app manifest tell the browser its address once they have loaded. The
  browser reads such manifests itself, as the W3C specification describes: name, start URL and scope of the page's
  origin, display mode, colors and icons. A manifest whose start URL points to another origin falls back to the
  page, and one without a name or a PNG icon is not offered for installing.
- Installed apps are kept in the profile (`Apps.json`, readable by the user alone) with their icons, which are taken
  only as PNG files up to 1024 pixels. Installing, the app window and the launcher follow in the next steps.

### Refused navigations end at once and say why
- When the browser refuses a website's navigation to one of its own pages or to a page in a `data:` URL, the
  navigation now ends as canceled in the website's process too. A click on such a link returns at once, also through
  WebDriver, instead of after the load times out, and the page stays as it was.
- At the bottom of the window, where link addresses show, a short notice says for four seconds that websites may not
  open that address.

### Favicons in the lists of sites
- The lists of sites in the settings show each site's own favicon: "Ausgeschaltet auf" of the content blocker, the
  saved passwords and passkeys, and the website data. It comes from the history the browser keeps on the device; the
  settings ask no website for one, so no site learns that it is listed. A site without a stored favicon keeps its
  tile with the first letter.

### Measured again
- Documentation/Performance.md compares 2026.48.118 with 2026.48.120: the first window is ready in 373 instead of
  583 ms, pages load as fast as before, and the browser needs about a quarter less memory.

### A switch for unlocking with the system that says why it does not turn on
- The switch "Mit Fingerabdruck oder Systemanmeldung entsperren" no longer stays off without a word. Below it, the
  settings say what is missing: the passwords are still locked, the system's keyring (Secret Service) does not
  answer, polkit cannot be reached, or the keyring refused the key. Once it is set up, they say so too.

### Exporting passwords for Bitwarden and other browsers
- Under Passwörter und Passkeys → Sichern, the export offers three formats: the browser's own file, a
  password-protected JSON file in Bitwarden's format, which Bitwarden and Vaultwarden import and which stays
  encrypted (Argon2id, HKDF, AES-256-CBC with HMAC-SHA256), and CSV for Chrome, Firefox and KeePassXC.
- CSV is not encrypted. The settings say so in red, ask to confirm it, and name the file "UNVERSCHLUESSELT"; fields
  that a spreadsheet would take for a formula are quoted so that opening the file runs nothing.
- Importing takes Bitwarden's password-protected exports too, with Argon2id or PBKDF2, within bounds that keep a
  hostile file from taking all memory.

### A new mark on the menu button
- The menu button at the top left shows a new Dumango mark: a "D" in the logo's violet with an orange mango leaf, two
  flat colors that stay clear at the button's size, in lighter shades on a dark tab strip. A private window keeps its
  mask.

### Pop-up blocker with a hint and a choice per site
- Pop-ups and redirects that no click opens stay blocked, as before. A switch under Datenschutz und Sicherheit turns
  this off for all sites and is kept now; before, only a menu entry for developers changed it, until the next start.
- When the browser blocks a pop-up, an icon in the address bar says so. Its menu tells how many the page wanted to open
  and allows them for the site from now on, or opens the settings.
- The choice for a site holds for its frames too, in the website's process and in the UI process alike. Before, the
  UI process ignored a site the user had allowed pop-ups for.

### Security fixes from the review of 2026.48.118
- A website can no longer open the browser's own pages, such as the settings, by navigating, by a link, in a new
  window or in a frame, which let it set them up for a click. The address bar, bookmarks, menus and the browser's own
  pages still open them.
- A website can no longer open a whole page held in a `data:` URL in a tab, which fake sign-in pages use. Pictures
  (but SVG), plain text, JSON and PDF still open, and so does every `data:` URL from the address bar.
- The UI process writes the reader view's article anew from a short list of elements before it shows or keeps it, so a
  compromised website process cannot put script or event handlers into it; articles saved by earlier versions are
  cleaned the same way. The reader view's own script moved into a file, and the page allows no script written into it.
- What the browser writes into the profile is readable by the user alone: new folders 0700 and files 0600, also with
  `--profile-path`. Databases and settings files written before get the same permissions; the profile's own folders
  were 0700 already. Downloads keep the permissions the user's other programs give a new file. Windows keeps its
  per-user profile folder rights.

### Saved sign-ins on pages that focus their sign-in field
- On sign-in pages that focus the account field as they load, such as those of Gitea, Forgejo and Codeberg, a click
  into the field offers the saved sign-ins again. With several sign-ins for the site, or while the passwords were
  locked, nothing was offered there before.

### Passwords and passkeys at a glance
- The settings page for passwords and passkeys has a row of segments at the top: Passwörter, Passkeys, Adressen, Schutz
  and Sichern, each with its count. Every segment fits on the page without long scrolling, and the arrow keys move
  between them. The warning about the key file leads straight to the master password.
- While the passwords are locked, the backup segment says that exporting needs them unlocked, with a button that
  leads there; before, the export was gone without a word.

### Translating pages on this device on Linux
- Pages can be translated on Linux now, entirely on the device with Bergamot, the engine Firefox translates with.
  The text of a page never leaves the computer.
- The language models are downloaded on demand from Mozilla's model server when a language pair is first needed,
  about 20 to 40 MB per direction, checked against their SHA-256 and kept in the profile. Pairs without English
  translate through English.
- The translation helper runs as a process of its own that the kernel lets read nothing but the models (Landlock).
  A system call filter (seccomp) refuses it every socket, starting programs and looking into other processes, and
  where the kernel has no Landlock, the helper does not start at all.
- Words of neighbouring parts of a sentence do not run together, and text that must stay as it is, such as code,
  stays untouched.
- On Windows, local translation is still to come.

### Fixes from testing
- Restoring a session with tabs in the background no longer crashes when their icons arrive before they load.
- Closing a window right after it appears is no longer lost while its tabs are still starting.
- After closing many tabs, at most three idle network helpers stay for later visits instead of one per site.
- A tab no longer crashes when a page ends a worker that used IndexedDB: the timer that stores changed databases
  belonged to the worker's thread and outlived the worker's memory.
- The screen reader script works with Orca 51.2 again, which renamed its structural navigation modes.
- Tests that run side by side no longer see each other's IndexedDB databases, and two worker tests that timed out on
  busy machines wait long enough now.

### A calmer reader view
- Sentences stay whole: text in `<span>` and other inline elements no longer becomes a paragraph of its own, and words
  next to them no longer run together. Text outside paragraphs is put together into paragraphs.
- Line breaks pages use for spacing are reduced to one at most, none at the start or end of a block, and empty
  blocks are left out.
- Pictures in links are kept, figures without a picture are left out, and captions sit below their picture with
  some room. A lead that a page keeps apart from the rest, as encyclopaedias do, is part of the article, and edit
  links are left out.
- The reader view is offered only for a page that reads like an article: enough text, little of it in links, and at
  least a few paragraphs of some length.

### A quiet hint when selecting a screenshot area
- Selecting an area no longer shows a card with buttons over the page. A small hint at the top says how it works,
  disappears as soon as the frame is dragged and so never covers it. The other choices are in the screenshot
  button's menu already.

### Spell checking on Linux
- Text fields are checked as the user types, with the system's dictionaries through Enchant, locally: no text leaves
  the device. A word is right if the German, the English or a dictionary of the system's languages knows it, as text
  often mixes them. The context menu offers corrections, and ignoring or learning a word.
- Enchant is loaded when the system has it, as most Linux desktops do; without it nothing changes. On Windows,
  spell checking is still to come.

### Addresses filled in automatically
- Under Passwords and passkeys, a new card "Adressen" keeps addresses: name, company, street, postal code, city,
  country, e-mail and phone. They are sealed with the passwords' key and readable only while the passwords are
  unlocked.
- In a form that asks for at least two parts of an address, focusing one of its fields offers the saved addresses.
  Picking one fills the empty fields; what the user typed stays. Fields are recognised by their autocomplete values
  and by German and English names such as Vorname, PLZ, Ort, street or zip. Sign-in forms get no address.
- While the passwords are locked, the offer unlocks them first.

### DNS over HTTPS
- Under Network, the DNS provider can now be Cloudflare, Quad9 or Mullvad, encrypted over HTTPS, so the names of the
  sites visited stay private on the way. Under "Eigener DNS-Server" any server works with type HTTPS and its path.
- The queries go over HTTP/2 where the server offers it, as Quad9 and Mullvad only do, on one connection the queries
  share, on a thread of their own. The server's certificate is checked like any other, and its own name is looked up
  once by the system.
- A path that could change the request is refused, and the system's DNS is used instead.

### Encrypted export and import of passwords
- Under Passwords and passkeys, "Sichern und übertragen" saves all logins to a file for a backup or another device.
  The file is encrypted with a password of its own, at least twelve characters, using AES-256-GCM with a key Argon2id
  derives from it, as for the master password. Without that password nothing in it is readable, not even the sites.
- Exporting needs unlocked passwords and, where one is set, the master password once more. The file is saved where the
  user chooses and is readable only by them.
- Importing asks for the file and its password; a wrong password or a changed file is refused, and logins that are
  already saved are kept as they are.

### Phishing lists load from a checked index
- Each phishing and malware list is saved with an index of its entries when it is updated. At the start the browser
  loads the index instead of parsing the list: for Phishing.Database with about 390,000 hosts that takes about 2 ms
  instead of about 51 ms.
- The index names the size and time of change of its list and carries a checksum of its entries, which must be in
  order. An index that is damaged, cut short or made from another list is not used: the browser parses the list as
  before and writes a new index.

### New tabs start without parsing the filter lists again
- The browser builds an index of the content blocker's rules once in its main process and keeps it beside the lists.
  Each new tab process loads that index instead of parsing the lists: for EasyList, EasyPrivacy, the cookie list and
  EasyList Germany that takes about 1 ms instead of about 100 ms.
- The index is built again on another thread whenever the lists or the own filters change, and until it is ready new
  tabs get the rules as before. Matches, exceptions and hidden elements stay exactly the same.
- Tab processes never build an index for others, and an index from an earlier run is only used once it loads, so a
  damaged file is rebuilt rather than turning the blocker off.

### Screenshot area selection shows its frame, and screenshots leave no trace
- Selecting an area works with pages the GPU draws too: the browser now reads the picture back from the compositor
  where it has no copy in memory, so the selection opens instead of the visible part being saved. Should no picture
  be ready, a short notice says so rather than saving something else.
- The page dims a little, and the area being dragged shows with an outline in the accent colour and its size in
  pixels beside it. Enter takes the area while it is dragged, letting go takes it as well, Esc cancels.
- A screenshot is always saved as a PNG file: a name with another ending gets `.png` added, and an existing file of
  that name is not overwritten. The picture is released once it is written.
- In a private or banking window the save dialog is the browser's own, so the system does not add the file to its
  recent files, and the folders the dialog remembers are put back once it closes.

### Screenshots from the address bar
- A quiet screenshot button stands in the address bar, before the bookmark star. Its menu takes the visible part of
  the page, the whole page including the parts further down, or an area dragged out on the page.
- Every screenshot asks where to save it, so nothing is stored by itself, in a private or banking window either.
- The reader view's button follows a change of theme too.

### Security: proxies cannot lead the banking window or certificate fetches astray
- The banking window pins a proxy that would resolve names itself to the addresses it checked: a SOCKS proxy gets the
  address in place of the name, and an HTTP proxy tunnels to that address, while the TLS connection inside still checks
  the certificate for the name. So a proxy can no longer resolve a bank's name to a device on the local network. This
  holds for requests and WebSockets alike.
- Intermediate certificates missing from a server's chain are resolved and checked by the browser even behind a proxy:
  a SOCKS proxy gets the checked address, and behind an HTTP proxy, which would resolve the name where nothing can pin
  it, none is fetched. The names are those of certificate authorities.

### The first pages after a start draw sooner
- The compositor keeps the GPU driver's pipeline cache and the shaders Skia translated in the profile's cache, so a
  later start does not compile them again. In a test with the same page, the compositor needed 310 ms of CPU time in
  its first twelve seconds instead of 500 ms. The cache is written five seconds after the start and then every half
  minute if something is new, each entry checked against its key when read; tests start without it. Version
  2026.48.108.

### Broader protection from tracking and fingerprinting
- A link a page follows to another top-level page loses the query parameters that only track the user, such as
  utm_*, fbclid, gclid, msclkid and mc_eid, and a known click redirect of Google, Facebook, Instagram, Messenger,
  Reddit, YouTube, Steam or Slack leads straight to its destination, if that is a page on the web. An address the user
  typed, a form's data and sites exempted from blocking stay as they are.
- Another site gets no more than a page's origin as the referrer, whatever policy the page set.
- BroadcastChannel keeps an embedded site's frames apart for each top-level site, as its storage already is, so a
  tracker's frames on two sites cannot talk to each other. Shared workers and cookies were partitioned already.
- With the fingerprinting protection, an offline audio rendering, which audio fingerprinting sums up, carries noise of
  its site far below what anyone can hear, and a page finds only fonts that come with most systems by their name, so it
  cannot tell which ones the user installed. Fonts a page loads itself and the browser's own fonts are unaffected; the
  WebGL renderer was named by its family already, and the number of cores rounded.
- Tests cover the tracking parameters, the redirect links, BroadcastChannel and the audio noise. Renderers of tests
  keep the standards' behavior. Version 2026.48.107.

### Security: remaining gaps of the banking findings closed
- A top-level page's redirect to an address the phishing lists name is no longer followed: the renderer asks the
  browser before it follows a redirect, and the warning takes the page's place. The listed page is not fetched at all;
  the test checks that its server never hears from the browser.
- The banking window checks where a name leads before its requests and WebSockets connect also behind a proxy that
  resolves names itself, and refuses names that lead to this device or the local network. The proxy still gets the
  name, as before.
- The cookies an earlier version kept for the banking window in its own profile are deleted at its start; no other
  profile's cookies are touched. Version 2026.48.106.

### Clearer installation guide
- The READMEs explain building and installing step by step for Fedora, Debian and Ubuntu, and for Windows through
  WSL2, with the commands to install, update and remove the package `dumango-browser` on each, the versions of Qt and
  CMake it needs, and the disk space a build takes.

### Strong passwords for new accounts
- A password field that asks for a new password, as a sign-up form's does, offers "Sicheres Passwort verwenden" when
  it gets the focus: 20 characters of lower and upper case letters, digits and symbols from the system's random
  source, with none that look alike. Choosing it fills the field and its confirmation, and the browser offers to save
  it as with any other sign-in. Private windows suggest none, as they keep no passwords. Version 2026.48.105.

### Tests for the renderer sandbox and the messages of renderers
- On Linux, a test applies the real sandbox of the renderer and checks that a renderer taken over by a page can
  neither read nor change the user's files, nor list the home directory, open network or local sockets, or start a
  program.
- Every build decodes messages of each ID with random and cut-off contents for the RequestServer and for the browser's
  endpoints that renderers, internal pages and workers talk to, as a fuzzer would make them. Meta/Fuzzers has fuzzers
  for the same decoders, to run for longer.

### Security: banking window and phishing protection tightened
- A page that redirects to one the phishing lists name now leads to the warning as well, in every window: each
  address a navigation reached is checked before the page's content loads. Before, only the first address was.
- The banking window keeps its cookies in memory only, so that those with an expiry date go too once it closes.
  Before, they stayed in the profile.
- Saving a link or an image from the menu, and downloading again from the downloads page, go through the banking
  window's download rules, which every download now passes in one place. Before, saving a link went around them.
- The banking window's WebSockets keep to the rules of its requests: encrypted, and never to this device or the local
  network, neither by address or local name nor by a public name that leads there.
- Intermediate certificates missing from a server's chain are fetched from this device or the local network only for
  a server there itself, as a server on the internet could otherwise make the browser call into the local network.
  The banking window fetches none, as that would go unencrypted; its sites send their whole chain.
- The phishing protection test covers a redirect to a listed page. Version 2026.48.104.

### Embedded sites keep their storage apart for each site
- A site that a page of another site embeds, such as a tracker in a frame, gets local storage, session storage,
  IndexedDB and Cache Storage of its own for each top-level site, so it can no longer recognize the user across sites
  by what it stored. The storage key carries the top-level site for such an origin, and the browser keeps that
  partition apart in the profile. A site's own pages keep their storage as before.
- Deleting a site's data deletes what other sites stored in its pages as well, and the storage overview counts it for
  the site of the pages.
- What a page stored in IndexedDB or Cache Storage and the profile had not kept yet is written as the page unloads.
  Before, the changes of the last half second before a page went away together with its process could be lost.
- A test embeds a site in two others and restarts the browser. Version 2026.48.103.

### Performance measurements written down
- Documentation/Performance.md describes how the performance work of 2026.48.92 to 2026.48.102 was measured and lists
  the results, from the first window to the new tab page.

### A quieter new tab page
- The clock of the new tab page changes once a minute, at the turn of the minute, and only while the page is seen,
  instead of every ten seconds in every open new tab.
- The weather of a place is fetched once for all the new tabs that ask at the same time and kept for ten minutes;
  an open new tab refreshes it every half hour only while it is seen, and catches up when it is seen again. The
  refresh button still fetches it anew. Version 2026.48.102.

### Video decodes ahead by memory, not only by frames
- The video decoder lends at most 128 MB of decoded frames ahead to the page, besides at most 32 frames, and always
  at least 4. A video in full HD keeps its 32 frames, one in 4K about 10, which spares several hundred megabytes while
  it plays. Version 2026.48.101.

### Caches are kept one response at a time
- The profile keeps each request and response of a Cache Storage cache as an entry of its own, written once when it
  comes, and each cache as a short entry that lists them. A change writes only the new responses and removes the ones
  that left, instead of writing the whole cache again, so a large cache costs no more to keep than its changes.
- The limit of 16 MB now applies to a single response instead of a whole cache, so large offline apps keep their
  caches across restarts. A cache an earlier version kept whole is read as before and moves to entries the first time
  it changes; nothing is lost on the way. The pages and workers of a site see each other's changes as before. A test
  restarts the browser with old and new caches. Version 2026.48.100.

### Fewer wake-ups for hidden tabs
- While there are hidden tabs, the browser looks at them every 30 seconds instead of every 5 as long as the system has
  memory to spare, and every 5 seconds again once it runs short, so an idle browser wakes up less and saves power.
  Version 2026.48.99.

### Pages wait less for a busy cache entry
- A request whose cache entry another request is still writing waits for it only while it makes progress, now for
  3 seconds without progress instead of 10 and at most 10 seconds instead of 30, and then fetches from the network,
  so that a page does not stay blank behind a stalled or slow transfer of the same address. Version 2026.48.98.

### The address field searches the history about four times faster
- The history keeps each address in the form the address field compares, lowercase and without its scheme and
  "www.", and each title in lowercase, ready in columns of their own that triggers keep current, instead of working
  them out for every entry on every keystroke. With 50,000 entries a search took 12 ms instead of 55 ms. An existing
  history gets the columns once, keeping all its entries.
- The storage registry test expects the IndexedDB areas that the browser keeps since 2026.48.88. Version 2026.48.97.

### A hung page no longer keeps a window open
- When a window closes, a page with a beforeunload handler that does not answer within five seconds, and shows no
  prompt meanwhile, is taken to hang, and the window closes without it. A page that does ask still waits for the
  user's answer. Version 2026.48.96.

### The session is saved in one go
- The tabs that changed since the last save are written in one transaction, which syncs the session database once
  instead of once per tab; should that fail, each is written on its own as before.
- An exit is recorded as clean only once everything of the session is on disk. If some of it could not be written,
  the next launch offers to restore the tabs instead of taking the older state on disk for all of it.
  Version 2026.48.95.

### Large sessions start one page at a time
- When a session comes back, the frontmost window's active tab loads at once, and the other tabs that load at the start,
  the active tabs of the other windows and the pinned tabs, follow 120 ms apart, the frontmost window's first. The other
  tabs still wait until they are opened. Version 2026.48.94.

### Phishing lists load in half the time
- The browser reads the hosts of a phishing list without making a string for each of them, and sizes the table for
  the whole list at once. With the lists of an everyday profile, about half a million hosts, loading them at the start
  took 66 ms instead of 145 ms, and the first window waits that much less. Version 2026.48.93.

### The first window appears sooner
- On Linux the browser loads the Vulkan drivers while its Hub starts, instead of afterwards when the first window's
  page is made. Measured on a fresh profile, the first window was ready after about 280 ms instead of 560 ms; the
  window itself was built in 50 ms instead of 370 ms. Version 2026.48.92.

### A compact warning about the key file
- The warning in the password settings is one short line with a shield symbol and a small button to the master
  password; hovering it explains the risk. The line about the key file above it no longer repeats the advice.
  Version 2026.48.91.

### A modern downloads page
- about:downloads groups the downloads under Heute, Gestern and Älter, newest first, with a search over names and
  addresses. Each download is a card with a file type symbol tinted by kind (document, image, video, audio, archive,
  program), its name, size, source site, time or date, status and a progress bar, which shows the parts of a download
  over several connections as well.
- The actions are quiet icons on the card: open and show in folder, pause, resume and cancel, or download again after
  a failure or cancellation. A ⋮ menu copies the address and removes a finished entry from the list, leaving its file.
  "Liste leeren" clears the finished entries, and an empty list shows a symbol. The download history in the profile
  stays as it was across updates. Version 2026.48.90.

### Hints toward a master password
- When the passwords' key lies in a file only, the password settings warn that whoever gets at that file, through a
  backup or malware, can read the passwords, with a button to the master password.
- After the first password is saved that way, the browser offers a master password once, in a dialog that opens the
  password settings or waits for later. The new setting masterPasswordOffered remembers that it asked.
- While a master password is typed, a meter shows how hard it is to guess, from very weak to strong. The estimate stays
  on the settings page. The password manager test checks all three. Version 2026.48.89.

### IndexedDB databases stay in the profile
- A website's IndexedDB databases outlive a restart: each database is kept as one entry in the storage area of its
  storage key, with its version, object stores, indexes, records and key generators. The browser stores the databases
  a write or upgrade transaction committed to half a second later, together with those of the transactions that
  commit until then, removes deleted ones, and loads a site's databases when its script first opens, deletes or lists
  one. Private windows and the banking window keep the area in memory, and deleting the site data deletes it.
- A database over 64 MB stays in memory, as a large cache does, and so do the databases of workers. An entry this
  build cannot read is left out instead of half loaded. A test restarts the browser to check it. Version 2026.48.88.

### The update dialog names the browser once, in its own title bar
- The update dialog draws its own title bar, with the Dumango logo right before the name Dumango Browser in its
  middle and a close button, instead of the window manager's title and a second line with logo and name. The name
  shows once and does not wrap, dragging the title bar moves the dialog, and Escape closes it. Version 2026.48.87.

### Logo and name at the top left of the update dialog
- The update dialog shows the Dumango logo and the name Dumango Browser at its top left, close to the edge, like a
  title bar, instead of the logo before its title. Version 2026.48.86.

### Service workers update when their script changes, can be unregistered, and stay out of third-party frames
- An update check compares the fetched script with the one the worker runs, by a SHA-256 digest that the profile keeps
  with the registration. A changed script at the same address now installs a new worker; before, only a new address
  or type did. An unchanged script installs nothing.
- `ServiceWorkerRegistration.update()` and `unregister()` work. Unregistering removes the registration from the
  profile, makes its workers redundant and resolves with whether there was one. A test keeps both so.
- The rule that keeps service workers out of third-party embedded frames is a policy of the browser, given to each
  renderer, so the tests of the standard run as written. Version 2026.48.85.

### Deleting a site's data empties its open tabs too, Beta, logo in the update dialog
- Deleting the data of a site empties the session storage and the IndexedDB databases of its tabs that stay open,
  beside its cookies, local storage and Cache Storage; before, those two stayed until the tab closed. A test keeps it
  so.
- The browser's stage reads Beta instead of Alpha, on the about page and in the READMEs.
- The update dialog shows the Dumango logo before its title, sharp on HiDPI screens. Version 2026.48.84.

### No usage data in the update check, no logo requests the browser does not need
- The update check asks for the signed release list and sends nothing else: no operating system and version, no
  distribution, architecture or kind of installation, and no counting of daily, weekly or monthly checks, as the
  README promises no telemetry.
- The new tab page asks no site for the logo of a built-in search engine, which the browser brings along, and asks
  for the logos of the favorites only while they are shown. Version 2026.48.83.

### No private examples in the repository
- Examples in comments, tests and the CHANGELOG use neutral addresses and names (192.0.2.10, printer.example.local),
  and Meta/sign_releases.py takes the signing key by option or the DUMANGO_RELEASE_KEY environment variable instead of
  naming a place on the maintainer's machine. The language buttons of the READMEs link to the full address, so they
  work on the repository's front page, and show the flags of the language.

### README in English
- README.en.md describes the browser fully in English; a button at the top of each README switches between Deutsch
  and English, drawn as a local SVG without any outside service. Both are kept up to date with every step.

### Locking hides the passwords a page showed
- When the passwords lock, by the lock in the toolbar, the screen lock or the time running out, an open settings page
  hears of it at once: passwords it showed in plain text and an open edit form go, and the list shows the locked
  state. Version 2026.48.82.

### Changing the master password cannot lose the passwords
- Setting, changing or removing the master password rewrites several files, and a crash in between could have left
  keys that no longer open the passwords. The files are now copied aside first, with a list of which existed; the
  copies go once all is written, and a change a crash interrupted goes back at the next start. A key that left the
  system keyring is removed from it only after the whole change, and leftovers are cleared at the next start. Key
  files are written beside themselves and moved into place, so they never hold half a key. Version 2026.48.81.

### Audit fixes: banking WebRTC, log list rollback, phishing lists from the start
- The banking window gives WebRTC no network access: it would have reached peers and local addresses past the rule
  that the banking window only connects, encrypted, to the bank.
- A Certificate Transparency log list older than the one the profile has, though validly signed, never replaces it,
  so an old list without the logs added since cannot be played back.
- The lists of the protection from phishing and malware come from the first start, whenever the browser may connect
  to services on its own, instead of waiting for the filter list choice; a list that comes back empty keeps the one
  before. The log list fetch, too, waits while the user turned automatic service connections off.
  Version 2026.48.80.

### The update feed knows the current version, and the main process keeps its memory to itself
- The signed update feed (Meta/releases.json) still named 2026.47.7. Every release now adds itself to the feed with
  the source archive of its own tag and signs it anew: `Meta/sign_releases.py --release <Version>`.
- The main process, which holds the unlocked keys of the passwords, lets no other program of the user attach to it
  and read its memory (Linux), and loads no DLLs from network shares (Windows), beside what it gave up before.
  Version 2026.48.79.

### Private window: readable menu bar, and what it keeps
- In a private window, the menu titles under the pointer were light on a light surface and could not be read. The
  surfaces of the menu bar there are now a light veil over the dark strip, as its tabs have, with a contrast of about
  13:1 (WCAG AA asks for 4.5:1).
- Checked what a private window keeps: its cookies, local and session storage, IndexedDB, Cache Storage, HSTS
  additions, blob URLs and site permissions live in a session of their own in memory and go when the last private
  window closes; it uses no disk cache, runs no service workers, records no history, offers no saving of passwords,
  keeps its tabs for no session restore and lists its downloads only while it lasts. Global Privacy Control and the
  fingerprinting protection apply, with a key of its own. Version 2026.48.78.

### Unlocking the passwords with a fingerprint or the system sign-in
- On Linux, the passwords can open after the system confirms the user, with a fingerprint or the user's password as
  the system is set up: polkit asks, by a rule the package installs (org.dumango.browser.policy), every time. The key
  of the master password then comes from the system keyring, where it is kept only while the user allows it in the
  password settings; changing or removing the master password renews or removes it. The unlock dialog offers "Mit
  Fingerabdruck entsperren" beside the master password, which keeps working. The banking window always asks for the
  master password. On Windows, Windows Hello follows in a later step; until then the master password unlocks.
  Version 2026.48.77.

### Progress while the filter lists load
- Updating the filter lists of the content blocker shows the same progress as the protection lists: a bar with
  "Liste 1 von 2" and the percentage, a line for each list with its number of rules and date, "Bereits aktuell" for
  a list that did not change, the reason in words for one that failed, and an overall result with "Erneut
  versuchen". An update that started on its own shows as well once the user asks. The settings test knows the new progress field. Version 2026.48.76.

### The search engines show their logos
- The built-in search engines show their colored logos in the search settings and on the new tab page, as the engines
  publish them on their sites. The browser brings them along (settings/search-engine-icons.js), so no site is asked
  for them at run time. The logos are trademarks of their owners and only name the engines. Version 2026.48.75.

### Settings sorted
- The categories of the settings stand in three groups with soft headings: Grundlagen (Allgemein, Darstellung,
  Suche, Tabs und Speicher), Schutz (Datenschutz und Sicherheit, Inhaltsblockierung, Website-Berechtigungen,
  Passwörter und Passkeys, Banking) and System (Profile, Erweitert, Über und Feedback). Datenschutz und Sicherheit
  begins with the protection from phishing and the settings for websites, then the browsing data.
- The progress of the protection lists and the answer to fetching the log list no longer show as empty bars while
  they are hidden. Version 2026.48.74.

### A home page of your own, and progress while the protection lists load
- Allgemein, Start: the home button can be hidden, and opens the new tab page or an address of your own, which the
  settings check as it is typed; one without its scheme gets https.
- Updating the lists of the protection from phishing and malware shows a progress bar with "Liste 2 von 3" and the
  percentage, then a line for each list, green "Fertig – n Einträge, Stand <Datum>", neutral "Bereits aktuell" or
  red with the reason, and an overall result with "Erneut versuchen" when a list failed. The settings only ask for
  news while the lists load. Version 2026.48.73.

### Home button, bookmarks bar and an answer when the log list is fetched
- As in Brave, a home button beside reload opens the new tab page, and the bookmarks bar with favicons and folders
  shows under the address field, also in profiles that had it hidden by default, once; hiding it afterwards sticks.
  Compact tabs that shrink to their icon, the highlighted active tab, the "+" beside them and the "Nicht sicher"
  badge were there already.
- Fetching the Certificate Transparency log list in the settings answers: the button turns into a spinner reading
  "Wird geprüft…", then a soft colored line says "Aktualisiert", "Bereits aktuell" or "Fehlgeschlagen" with the
  reason in words and "Erneut versuchen"; the date of the list changes at once. Version 2026.48.72.

### The Certificate Transparency log list updates itself
- The browser fetches the log list Chrome uses from Google (log_list.json with log_list.sig) in the background, at
  most once a day, checks Google's signature against the key built into the browser, and keeps the newest valid list
  in the profile, written in one step. A list that does not carry Google's signature is refused, and the last valid
  one stays. The bundled list is refreshed with every release.
- Datenschutz und Sicherheit shows whether the check runs and the date of its list, with a button to fetch it now.
  Should the list ever be older than 70 days, the page says the check is paused while a new list is fetched, instead
  of turning it off silently. Version 2026.48.71.

### How long the passwords stay unlocked
- The dialog that unlocks the passwords with the master password asks how long they stay unlocked after their last
  use: 1 minute, 15 minutes (the default), 1 hour, 4 hours or until the browser closes. The choice is remembered, and
  the settings change it too.
- While they are unlocked, a lock in the toolbar says for how many minutes more; a click locks them at once. They also
  lock when the screen locks, when the system goes to sleep, and on Windows when another user takes over.
- The banking window asks for the master password every time: the passwords lock again half a minute after each use.
- The keys of the passwords and passkeys stay out of the swap space (mlock, VirtualLock) and are overwritten when they
  lock. They never leave the main process. Version 2026.48.70.

### Certificate Transparency
- As in Chrome, the certificate of a public site must have been published in at least two of the known Certificate
  Transparency logs, so that a certificate an authority issued in secret, or for an attacker, is refused. The browser
  checks the signed timestamps against the log list Chrome uses (Base/res/ladybird/CTLogList.cnf, made from Google's
  list with Meta/generate-ct-log-list.py) for 70 days after the list's date; an older list checks nothing. Timestamps
  embedded in certificates that OpenSSL misses are read from the certificate itself. Sites of the local network,
  certificates the user trusts by exception and roots given on the command line are left alone. Checked on Spiegel,
  GitHub, Tagesschau, Amazon, Wikipedia, YouTube, PayPal and Reddit; a test site without timestamps is refused.
  Version 2026.48.69.

### The browser stays quick with service workers on every site
- Since service workers run on every site, sites like YouTube and WhatsApp fill their caches one response at a time,
  and each response wrote the whole cache into the profile again, on the browser's main thread. The main process grew
  to gigabytes and the browser and its settings hung. Changed caches are now written together half a second later,
  a new cache at once so the other pages of the site see it, and a cache larger than 16 MB stays in memory only.
  Such caches stored by the earlier version are dropped and refilled by their site. With five service worker sites
  open, the main process now stays below 100 MB and the settings open at once. Version 2026.48.68.

### Fingerprinting protection and Global Privacy Control on by default
- As in Brave, what a page reads back from a canvas (`toDataURL`, `toBlob`, `getImageData`, `OffscreenCanvas`) and
  from WebGL (`readPixels`) carries faint noise: the lowest bit of a few opaque pixels flips, the same for every read
  of a site during a session and different for every other site, every private window and every new start, so the
  device cannot be followed from site to site. WebGL names the graphics card's vendor and family only, and
  `navigator.hardwareConcurrency` rounds down to 2, 4 or 8. On by default, switch under Datenschutz und Sicherheit.
- Global Privacy Control is on by default, as in Brave, also for existing profiles once; turning it off afterwards
  sticks.
- The content blocker test that failed once in a full run passes again and again, also under load.
  Version 2026.48.67.

### Pages and their service worker talk to each other
- A page posts a message to its service worker with `postMessage`, also with a `MessageChannel` port for the answer,
  and the worker answers on that port or through `clients`: `matchAll()`, `get()` and `Client.postMessage()` reach
  the page, whose `navigator.serviceWorker` receives the message. `claim()` resolves at once, as the page that
  started the worker is controlled by it already; `openWindow()` waits for notifications, which service workers
  cannot show yet. Version 2026.48.66.

### Service workers for every website
- Service workers are on for every website, as in other browsers, so web apps work offline and load faster on a return
  visit. They are off once more under Erweitert, and the choice sticks; having them off from the time they were a
  preview counts as no choice.
- As other browsers do, private windows and the banking window keep none, a frame embedded by another site registers
  none, and a site whose cookies are blocked neither registers one nor is answered by one it registered before.
- Checked on twelve large websites, among them YouTube, WhatsApp Web, Element, Excalidraw, Squoosh, GitHub, Wikipedia,
  Spiegel and Tagesschau: all load, and a web app opened again is answered by its service worker. Version 2026.48.65.

### A modern dialog for reporting phishing
- Reporting a site as phishing asks in the same style as the other dialogs: a softly tinted shield with an exclamation
  mark, the site's address as a chip, the public report services in a rounded choice and the colored button
  "Melden und sperren". Version 2026.48.64.

### A modern list of passwords and passkeys
- The passwords and passkeys show a softly tinted symbol beside their title with the number of entries, a colored
  tile with the first letter for every site, the account in its own line and the date below it; the actions come
  forward under the pointer and deleting turns red. The tiles stand in for site icons, since fetching those would tell
  every saved site that its sign-in is kept here.
- The list shows 25 sign-ins at a time with a button for the next ones, and the search, with a magnifier like the other
  search fields, narrows them as you type and shows how many match.
- Hidden forms and buttons of the password settings stay hidden: the unlock field no longer shows while the passwords
  are unlocked. Version 2026.48.63.

### The settings follow their own links
- The settings follow a change of their address, so "Öffnen" at "Passwörter und Passkeys" in the privacy settings
  opens the passwords, as every other link within the settings does. Dialogs keep as much room below their buttons as
  above their symbol. Version 2026.48.62.

### Importing passwords asks for the master password
- Taking passwords over, from another browser or from an export file, asks for the master password in its modern
  dialog when the passwords are locked, and goes on once they are unlocked, instead of only saying that they are
  locked. The hint of the import says that the passwords of Firefox, Chrome, Brave and Opera come over with the
  "Passwörter" option, without an export file. Version 2026.48.61.

### Statistics and weather as cards of one size
- On the new tab page the statistics and the weather are cards of the same width and height, at the same height at
  the bottom, with headings that look alike; in a window too narrow for both they stand one above the other, as wide
  as each other. Version 2026.48.60.

### Security keys on Windows
- On Windows the browser asks security keys through the system's WebAuthn (webauthn.dll) instead of libfido2: to sign
  in, with the AppID of keys registered with U2F, and to register a key. Windows shows its own dialog for the touch
  and the PIN. The client data the browser wrote goes to Windows as it is; the public key of a new credential is read
  from its authenticator data. This part is built for Windows but could not be run there yet. Version 2026.48.59.

### Passwords straight from Firefox
- Taking data over from Firefox can take its saved passwords too, without an export file: the browser reads copies of
  key4.db and logins.json, opens Firefox's key with an empty primary password (PBES2 with PBKDF2-SHA-256 and AES-256),
  decrypts the logins (AES-256-CBC, or Triple DES as older versions sealed them) and saves them sealed in its own
  password manager at once. A Firefox protected by a primary password is reported, and its passwords then come over
  through its export file. Version 2026.48.58.

### JavaScript, cookies and pop-ups for single sites
- The settings of a website choose whether it may run JavaScript, keep cookies and open pop-ups and redirects, in
  place of the general rule: scripts and cookies are allowed and pop-ups without a click blocked unless the user
  chose otherwise for the site. A site kept from scripts runs none, in its frames in other processes too; one kept
  from cookies neither sets nor reads any, through scripts or HTTP, for its subdomains as well; one allowed pop-ups
  opens them without a click. The choices are kept with the profile and reset with the site's other settings.
- The camera has a row that says it is not supported yet, as the engine has no camera access. Version 2026.48.57.

### Registering a security key
- A site can register a security key such as a YubiKey now: a site that asks for one (authenticatorAttachment
  "cross-platform") gets it from the key right away, and the dialog that creates a passkey offers "Sicherheitsschlüssel
  verwenden" whenever a key can be reached. The key asks to be touched, and for its PIN when it wants one; a key that
  holds a credential the site excluded is refused as already registered. A private window, which keeps no passkey of
  its own, registers on a security key. The credential stays on the key; the site gets its public key and an
  attestation of the format "none". Version 2026.48.56.

### Modern dialogs for passkeys, the master password and security keys
- The dialogs that create a passkey, sign in with one, unlock the passwords with the master password and ask for the
  PIN of a security key look like the update dialog now: a round, softly colored symbol (a violet key for passkeys,
  an amber lock for the master password, a teal security key for its PIN), title, text, the field or the accounts,
  and a main button in the symbol's color; Enter confirms. They share one dialog, which the update dialog uses too.
  Version 2026.48.55.

### Engine menu in the search field of the new tab page
- As in Brave, the search field of the new tab page starts with the logo of its engine and an arrow: a click opens a
  menu of the built-in engines with their logos, fetched from their sites, and the one chosen is used for the field's
  searches from then on. Without a choice, the browser's own engine is used.
- The new tab page keeps what the user chose on it, the hidden parts, the engine and the place of the weather, in the
  browser's settings: the page has no storage of its own, so they were forgotten with every new tab before.
  Version 2026.48.54.

### Service workers as a preview in the settings
- Einstellungen → Erweitert → "Service Worker (Vorschau)" lets pages use service workers without the command-line
  switch for experimental interfaces, and exposes only them: ServiceWorker, ServiceWorkerContainer,
  ServiceWorkerRegistration and navigator.serviceWorker. It is off by default and applies to tabs opened afterwards.
  Version 2026.48.53.

### Page loads through the service worker
- A navigation of a document goes through Handle Fetch: when the document that navigates (or that a reload or an
  address entered replaces) is of the same origin, its thread finds the registration whose scope the URL matches and
  asks its active worker, so a web app loads its pages from its caches, also with no network. A navigation from
  another site still goes to the network, as its process may not learn the registrations of the site it goes to.
- The browser process takes the response a page process made for a navigation only when that process has hosted
  documents of the response's site alone and the profile keeps a registration of that site whose scope covers the
  URL; any other response a page process makes up is still refused.
- A test of the error page after a failed redirected navigation looks for the German text of the page.
  Version 2026.48.52.

### Service worker registrations outlive the browser
- A registration whose worker activated is kept in the profile (web storage endpoint "ServiceWorkerRegistrations":
  scope, script URL, worker type and update via cache mode), and forgotten once it is unregistered. The first page of
  the storage key after a restart brings the registrations back with their active workers, which start again as soon
  as a page needs them, so the worker controls its pages and answers their requests after a restart, also from its
  caches. Version 2026.48.51.

### Cache Storage outlives the browser
- The caches of pages and service workers are kept in the profile, in the browser process's web storage under the
  "Caches" endpoint: each cache with its requests (method, URL, headers) and its responses (type, status, headers,
  URLs and body), read once from a copy of the body. They are loaded the first time a page or worker uses Cache
  Storage and written after every change, so they are there again after a restart. A page sees at once what a service
  worker of its site put in its caches. Deleting a site's data deletes its caches; private windows and the banking
  window keep them in memory only. Opaque responses stay in memory. Workers reach the browser process over their own
  connection. Version 2026.48.50.

### Signed RPM packages
- `Meta/dumango.py package` signs an RPM inside with the maintainer's GPG key when rpmsign is installed (the key comes
  from `DUMANGO_PACKAGE_SIGNING_KEY` or git's `user.signingkey`), beside the checksum and the detached signature, so
  that rpm and dnf can check the package themselves once the key is imported. Version 2026.48.49.

### Passwords straight from Chrome, Brave and Opera
- Taking data over from a Chromium-based browser can take its saved passwords too, without an export file: the
  browser reads its "Login Data" from a copy, gets its key from the system keyring on Linux (asked only when a password
  needs it) or from DPAPI on Windows, decrypts the passwords and saves them sealed in its own password manager at once.
  Sign-ins it already knows stay as they are; passwords the other browser sealed so only it can open them are counted.
- The profile of a Chromium-based browser the user used last, as its "Local State" names it (such as "Profile 1"), is
  the one taken over, also for bookmarks and history. Version 2026.48.48.

### Statistics of the new tab page on one line
- The labels and values of the statistics on the new tab page stay on one line each ("Tracker & Werbung blockiert"),
  the hint below takes the width of the card instead of widening it, and statistics and weather share the bottom
  row even in a small window. Version 2026.48.47.

### Sign in with a security key such as a YubiKey
- A site that asks for a passkey the browser does not keep itself, such as Google's sign-in with a security key, now
  gets it from a security key the user plugs in: the browser asks the key over USB with the system's libfido2 (CTAP2,
  and U2F for older keys), and the key waits up to a minute for the user to touch it. A key with a PIN asks for it
  when the site wants the user verified. Keys registered with U2F are found by their AppID, which a site may name only
  for itself; Google's sites may name the one of their security keys on gstatic.com. The answer counts only for the
  page it was asked for. On Windows, security keys follow with the system's own WebAuthn. Version 2026.48.46.

### Link to get a Google Safe Browsing key
- Einstellungen → Datenschutz und Sicherheit → "Zusätzlich Google Safe Browsing" has a link "API-Schlüssel besorgen"
  that opens the Safe Browsing API in the Google Cloud Console in a new tab, with a short hint on how to create the
  key. Links of the settings to the web open in a new tab, and only HTTPS ones. Version 2026.48.45.

### Logos and weather on the new tab page
- The favorites on the new tab page show the logo of their site, fetched afresh from the site whenever the page opens
  (at most every half hour per site): the largest icon the site names, such as its Apple touch icon or SVG logo,
  otherwise its favicon. The last logos show until the new ones arrive.
- A weather card at the bottom right shows the current weather of a city the user picks with the location button:
  temperature in °C, a softly colored symbol, today's high and low, felt temperature and wind, and a button to
  refresh it. It comes from Open-Meteo, which is free and needs no account; nothing is asked for before a city is
  chosen, and no request carries cookies. The gear can hide the card. Version 2026.48.44.

### A modern answer to "Nach Updates suchen"
- Checking for updates answers in a dialog of its own with a softly colored round symbol: a green check when the
  browser is up to date, a blue download arrow and the step from the installed to the new version when an update is
  ready, and a red mark with "Erneut versuchen" when the check failed. An automatic check still shows its quiet card in
  the window. The last English buttons of the update notices are German now ("Überspringen", "Neu starten").
  Version 2026.48.43.

### Site menu heading on one line
- The state of the connection at the top of the site menu stays on one line instead of breaking short text: it reads
  "Verschlüsselt · Zertifikat akzeptiert" for a certificate the user accepted and "Unverschlüsselt · von dir vertraut"
  for a site the user trusts without encryption. Version 2026.48.42.

### A normal window points to the banking window
- On the site of a well-known bank, savings bank, broker or payment service, or of a bank the user saved in the
  banking window, a normal tab shows a bar that offers to open the page in the sealed-off banking window; the tab then
  closes. The list ships with the browser and the check runs on this device only: a look-alike domain never counts.
  "Nicht mehr für diese Seite fragen" remembers the site, and Einstellungen → Datenschutz und Sicherheit turns the
  hint off. Not on Windows, which has no banking window yet.
- Restoring the tabs after a crash, and the update notice, no longer crash the browser on their German text.
  Version 2026.48.41.

### Time zone in the settings
- Einstellungen → Allgemein → Region picks the time zone websites and the browser's own pages show times in. It is
  Europe/Berlin unless the user picks another one or the system's own; it applies to tabs opened afterwards. An
  unknown name falls back to the default. Version 2026.48.40.

### Settings grouped in a sensible order
- The settings categories follow one order now: Allgemein, Darstellung, Suche, Tabs und Speicher, Datenschutz und
  Sicherheit, Passwörter und Passkeys, Banking, Website-Berechtigungen, Inhaltsblockierung, Profile, Erweitert and
  Über und Feedback. The settings open on Allgemein. The banking options have their own category, shown only in the
  banking window. Version 2026.48.39.

### The banking window is tested end to end
- A WebDriver test runs the banking window's rules in a profile of its own: an unencrypted page and an encrypted page
  on this device are both refused before any request reaches the server, no certificate exception is offered, and the
  settings show the list of the user's banks. WebDriver still never drives the real banking profile.
  Version 2026.48.38.

### Signed update information
- The update check believes releases.json only with a valid Ed25519 signature of the release key, fetched beside it
  as releases.json.sig, only while the feed has not expired, and never if its serial goes back behind the last one
  seen; otherwise it reports the check as failed. `Meta/sign_releases.py` raises the serial, sets the expiry and signs
  the feed with the private key, which stays on the maintainer's machine.
- `Meta/dumango.py package` writes a SHA-256 checksum and, with the maintainer's GPG key, a detached signature beside
  the package. Version 2026.48.37.

### Revoked certificates are refused
- The browser asks every server for a stapled answer of its certificate authority (OCSP stapling) and refuses a
  certificate that a valid, current answer says was revoked. Without a stapled answer nothing changes, as most
  servers send none and the authorities are moving away from OCSP. Version 2026.48.36.

### The address bar suggests from the whole history again
- The address bar's suggestions read the same history the browser keeps, Verlauf.db, instead of a database of their
  own that a fresh profile could not open ("SQL logic error") and that missed the pages of the browser's history.
  The pages and choices only that database had are taken over once; History.db itself stays as it is.
  Version 2026.48.35.

### The banking window asks first and stays off the local network
- With Google Safe Browsing set up, the banking window waits for its answer before it fetches a page, and a listed page
  is never fetched; without an answer, the local lists decide and the log says so. Other windows keep checking beside
  the load.
- The banking profile's network refuses a site name that resolves to this device or the local network, so no site can
  reach a router or another device by pointing its own name there. Version 2026.48.34.

### Passwords lock with the screen
- When the system locks the screen or the session, passwords and passkeys behind a master password lock too; the next
  sign-in asks for the master password again. On Linux the browser listens to the screen savers of GNOME and of the
  freedesktop specification and to logind, on Windows to the session's notifications. Version 2026.48.33.

### A calmer README
- The improvements over Ladybird in the README are grouped by area, each in a quietly colored box: security and
  privacy, interface and handling, reading and bookmarks, the project, and what is still in the works; the security
  fixes and the bug fixes have boxes of their own.

### A calmer bookmark card
- The card of the star in the address bar opens with a star on a tile in the accent, what happened and the site the
  bookmark is for. The folder list opens as a rounded list with the accent on the chosen folder and a hover state on
  its field; "Entfernen" turns red and "Fertig" darker on hover, both with a hand cursor. Version 2026.48.32.

### A new tab page of its own
- The new tab page shows a soft gradient from the accent over violet to magenta, calmer in the dark; a large clock
  with the date; the sites the user pinned as frosted tiles with their initial, and a tile to add one; a wide search
  field for the search engine chosen in the settings; and a card "Statistiken" with the requests the content blocker
  stopped in all, the bandwidth and the time that saved, marked as estimates. The gear at the top right shows and
  hides each part. No site is contacted for the tiles, so opening a new tab tells no one anything.
  Version 2026.48.31.

### Blocked hosts can be let through again with a visible button
- In the list of what was blocked on a page, "Erlauben" and "Blockieren" keep their whole width as small buttons in
  the accent, with a hand cursor and a hover state; a long host name gives way and is cut short instead.
  Version 2026.48.30.

### The banking window stays off the local network
- The network service of the banking profile refuses requests to this device and the local network by address or
  local name, such as 127.0.0.1, 192.168.x.x or example.local, as no bank lives there.
- A crash report from the banking window names only the bank's origin, never the page or what its address holds.
  Version 2026.48.29.

### The banking window always shows where the user is
- A page in the banking window cannot go full screen, so the address bar, the badge and the green frame stay in
  sight; the frame stays when the user puts the window in full screen too. The address bar shows the whole host as
  clearly as the domain there. Version 2026.48.28.

### A banking window that forgets and refuses more
- The banking window forgets its session cookies and web storage once it closes, keeps no disk cache and no history,
  and restores no session.
- It uses passkeys, as passwords, only behind a master password.
- A page listed as dangerous is never opened there; the warning offers no way past it.
- It downloads only documents a bank sends to keep, such as PDF, CSV, XML, spreadsheets and pictures, and refuses
  anything else, as it refuses anything unencrypted. Version 2026.48.27.

### Passwords are offered to save again, and filled in by themselves
- Most sites sign in with script: they cancel the form's submission and send it with fetch(). The password manager
  offered nothing then; it now offers to save the password when a page takes over the submission, and when a page the
  user typed a password into goes on without submitting a form.
- The question hangs from the address bar as a small card: "Speichern", "Später" and "Nie für diese Website", with the
  account's name editable before it is saved; a changed password is offered as "Aktualisieren".
- A page that loads with a sign-in form gets the one sign-in saved for exactly its origin filled in by itself, without
  overwriting what the user typed. With several sign-ins, or while the passwords are locked, the user picks one by
  clicking the field, as before. The banking window fills in only behind a master password. Version 2026.48.26.

### The banking window runs only sandboxed and isolated
- The banking profile refuses to start without its renderer sandbox; a renderer that cannot enter it ends instead of
  loading anything, as before. On Windows, whose renderers have no sandbox yet, the banking window is not offered.
- In the banking window every origin runs in a process of its own, whatever the process setting or a debugging option
  says. Version 2026.48.25.

### Banks are confirmed by their exact address
- A bank of the banking window is the exact HTTPS origin the user confirmed with "Als Bank speichern"; nothing is added
  by itself any more. Every page there that is not one of the banks, whether the user opened it or a bank went
  there, shows a bar saying so, with "Als Bank speichern" and "Im normalen Fenster öffnen". A link the user follows
  to another origin still opens in a normal window. Entries of the first version keep covering their domain.
  Version 2026.48.24.

### The banking window's network refuses anything unencrypted
- The network service of the banking profile refuses every unencrypted connection itself: no http: request, whatever
  asks for it, so no redirect, worker, fetch or download of the banking window goes unencrypted, and no ws: socket.
  It also lets libcurl speak HTTPS only.
- The page shown when a site cannot be reached is German, with the reason in plain words. Version 2026.48.23.

### Profiles in the settings
- Settings → Profile lists every profile of the installation with its color and size, and creates, opens, renames
  and deletes them. A profile keeps its folder name for good; its name and color are kept apart in Profiles.json, so
  renaming moves nothing. The default, the banking and the open profile cannot be deleted; deleting another asks for
  its name and moves its folders to the system's trash, on Linux and Windows, from where it can be brought back. A
  profile that is open or being opened, or one of whose folders is a link, is not deleted. Version 2026.48.22.

### The settings page is marked as sensitive
- On about:settings, where passwords, passkeys and permissions are managed, the address field has a quiet red frame
  and tint, and its tooltip says why, so the user always sees where they are. Version 2026.48.21.

### Calmer site data
- The dialog "Website-Daten" fits its content: each site is a row with a tile of its initial in the accent, its name
  and what it keeps, without the frame around the list; the search field has a magnifier and the accent while
  typing; the count and total sit in the footer beside "Alle löschen", which turns red on hover.
- Sizes on the browser's own pages are written the German way, such as "4,9 kB". Version 2026.48.20.

### The banking window is recognized at a glance
- The banking window has a green frame, kept when it is maximized, and a green "Banking" badge with a lock in front
  of every address, which opens the site settings like the usual icon there. Version 2026.48.19.

### Reload after changing a site's settings
- After the permissions of a site are changed or reset in the site information of the address bar, a bar above the
  page offers "Neu laden", as the page keeps what it was allowed when it loaded. The bar goes away once the page
  loads again, or with its close button. Version 2026.48.18.

### Fuzzers for what the browser process takes in
- New fuzzers in `Meta/Fuzzers`: the messages a renderer sends to the browser process, Set-Cookie headers, the rules
  for local hosts and banking sites, and the profile's settings and passkey files.
- The first runs found that a renderer could end the browser process with a WebDriver answer of an unknown type; the
  decoder now refuses it. The cookie parser ignores a name, value or path that is not UTF-8 instead of stopping on it.
- A test of the reading view loads its pages over HTTPS, as HTTPS-only is on by default. Version 2026.48.17.

### A link's target is easy to read
- The card with a hovered link's target has an opaque background, a clear edge and a soft shadow, so it stands out
  from any page; the rest of the address is quieter than the domain but stays easy to read. Version 2026.48.16.

### The banking window
- "Banking-Fenster öffnen" in the menu starts the browser with the banking profile; its title says
  "Banking-Fenster". A site the user opens there through the address bar becomes one of the user's banks, and a link
  the user follows to any other site opens in a normal window instead. Redirects, forms and the page's own
  navigations stay, as a bank's sign-in and payment steps pass through other sites. The settings of the banking
  window list the banks under "Datenschutz und Sicherheit", where each can be taken off the list.
- The tooltip of the menu button is German in every window. Version 2026.48.15.

### The banking profile, first part
- A profile named `banking` (`dumango-browser --profile banking`) keeps its own cookies, storage, cache, permissions
  and sign-ins, and is held to the strictest rules: pages load only over HTTPS, without the offer to load them
  unencrypted; no certificate is trusted by hand; camera, microphone, location and notifications are refused without
  asking; no other app opens; nothing unencrypted and no program is downloaded; WebDriver and the developer tools are
  off; and passwords and passkeys are kept only behind a master password. A menu entry and the list of bank addresses
  follow. Version 2026.48.14.

### Passwords lock themselves again
- With a master password set, passwords and passkeys lock again once they have not been needed for 15 minutes; the
  next sign-in asks for the master password. The time is set under "Passwörter nach Inaktivität sperren" in the
  advanced settings, from 0 (never) to a day. Version 2026.48.13.

### A browser process with fewer rights
- The Hub, which holds the profile's passwords, passkeys and cookies, gives up what it never needs: on Linux it can
  gain no rights through a program it starts, and writes no core file that would hold those secrets, both inherited
  by its helpers; on Windows it loads no extension DLL that the system would inject into every process.
  Version 2026.48.12.

### Calmer details of the chrome
- The preview of a tab, and every tooltip, has rounded corners; the gray band of the preview follows them.
- The target of a hovered link shows as a small rounded card above the bottom corner of the page, after a short
  moment so that it does not flash at every link the pointer passes. The site's domain stands out, the rest of the
  address is muted and gives way first when the address is long.
- The browser's own pages, such as a new tab, show the logo in gray and slightly faded in their tab.
- The menu of the address bar offers "Einfügen und … öffnen" and "Einfügen und nach „…“ suchen", and the browser's
  own pages have German titles in suggestions and lists.

### Tighter checks in the browser process
- Saving a password, offering saved sign-ins and filling them in now need the request to come from the process that
  the browser itself put the tab's top-level document in, with that document's origin. A frame of another site can
  no longer name the tab's origin to save or receive its passwords.
- Session cookies stay in memory and end with the browser, unless it restores the previous session, as other
  browsers do then too. Cookies with an expiry date are kept as before.
- The answer of Google Safe Browsing stops only the navigation it was asked for, or the page that navigation
  committed, and no other navigation the tab started meanwhile.
- The programs are built with indirect branch tracking and shadow stacks on x86_64, and `Meta/dumango.py package`
  checks before it builds the package that every program is position-independent, with full RELRO and stack
  protection. Version 2026.48.11.

### HTTPS by default, certificates trusted by hand only on the local network
- Sites load over HTTPS by default; a site without HTTPS asks before it loads unencrypted, and addresses of the local
  network stay as they are. A profile that had HTTPS-only off has it turned on once with this update; it can be
  turned off again in the settings, and that choice lasts.
- The browser offers to trust a certificate that does not fit only for a host of this device, the local network or a
  development setup: a private or loopback address, a single name such as "nas", or a name ending in .local, .lan,
  .home.arpa, .internal, .localhost or .test. A public site whose certificate does not fit is refused, and a
  certificate once trusted for good for a public site is no longer used; the entry stays in the settings.
  Version 2026.48.10.

### Safer passkeys
- The browser process checks every passkey request against the document it put in the page itself: the page must
  show a secure top-level document of its own, the relying party must be that document's site, and the client data
  that the passkey signs for is written by the browser process with that document's origin. A page that navigated
  while the dialog was open gets nothing. The dialog names the origin that asks.
- A passkey shows the user as verified only after the system checked who the user is, with the password of the
  user's account or a fingerprint through polkit; the package installs the polkit action for it. A confirmation in
  the dialog alone shows the user as present. A site that requires a verified user gets no passkey where the system
  offers no check, such as on Windows for now. Version 2026.48.9.

### Taking data over from other browsers
- The welcome page, and "Daten übernehmen" in the settings (Datenschutz und Sicherheit), find Firefox, Google Chrome,
  Brave and Opera on the device, as regular installations or as Flatpak or Snap, on Linux, Windows and macOS. One
  click takes their bookmarks (in a folder "Aus … importiert") and the 20,000 most recent pages of their history over.
  Their files are only read, from copies, so a browser that is open keeps working.
- Saved passwords come from the CSV file every browser exports them to; the page says where each browser offers that,
  and to delete the file afterwards. Sign-ins the browser has saved already stay as they are.

### Calmer site settings
- The settings of a website are laid out anew: its name in the header, every choice as wide as the others and with
  short labels, a site's own setting marked by a small dot and the accent around its choice instead of a word that
  moved the row, and the reset button in a footer of its own, clear of the dialog's edge. Version 2026.48.5.
- Its close button closes it again: it shared its id with the button of another dialog, which took every click.
  A test now clicks it as a pointer would. Version 2026.48.6.

### Dumango Browser everywhere the user looks
- The package installs into `/opt/dumango-browser` and starts in a terminal with `dumango-browser`; it is removed with
  `pkexec rpm -e dumango-browser`. Its install components are `dumango_Runtime`, `dumango_SystemIntegration` and
  the others.
- The build script is `Meta/dumango.py` (`Meta/ladybird.py` stays as a link to it). Its new command
  `./Meta/dumango.py package --install` builds the package for the system, RPM or Debian, and installs it with pkexec.
- The profile stays where it was, so bookmarks, settings, passwords, passkeys, history and downloads carry over.
  Version 2026.48.4.

### One text size
- All text of the browser's own interface is 13 pixels in the desktop's font: menus, dropdowns, dialogs, popovers,
  chips in the address bar, the tab list and the browser's pages (settings, history, bookmarks and the others), where
  it was 10 to 15 pixels before. The reader view keeps its own typography.

### Window buttons and open tabs
- The window's own buttons at the end of the tab strip are square with hairline glyphs and a soft rounded fill on
  hover, red for closing, as browsers draw them; minimize, maximize and close always show, with German tooltips.
- With tabs at the top, a chevron before them opens "Geöffnete Tabs": a search field ("Tabs suchen", with its shortcut
  Strg+Umschalt+A beside it), the heading, and a scrolling list 320 pixels wide in which each tab shows its favicon
  on a rounded tile, its title in bold on one line, and below it in grey its site and when it was last shown
  ("localhost • vor 5 Min."); the row under the pointer has a button to close the tab. The icons are drawn by the
  browser itself, no other browser's artwork is used.

### Tab preview with memory
- Hovering over a tab shows a card: its title in bold and larger, its site in grey, and on a grey band below the
  memory of the processes that render it ("Arbeitsspeichernutzung: 142 MB"), asked for each time the preview opens.
  The site keeps room to the band below it. Windows gets its own process statistics
  for this (private memory and CPU time), as Linux and macOS have them.

### Passwords and passkeys in the settings
- They have a section of their own in the settings, "Passwörter und Passkeys": the sign-ins with search, which can be
  shown, copied, edited in place (the account's name and the password) and deleted, the master password and the
  sites never saved for, and the passkeys, which can be renamed and deleted. The browser's menu opens it directly.

### Site information
- The popover of the address bar is laid out anew: the site with its favicon on a tinted tile and the state of the
  connection as a small pill (green when it is secure), then soft cards for the connection (the certificate with its
  issuer and how long it is valid), the protection (the content blocker, with what it blocked as a badge) and the
  site's settings, and the actions as tiles two by two.
- "Einstellungen" there opens the settings of just this website (`about:settings?site=<origin>#site`): what it keeps
  on the device (size and cookies, with "Daten löschen"), and its location, microphone, notification, autoplay, dark
  mode and content blocking settings, each "Standard (…)" until set for the site, which then overrides the general
  setting. "Berechtigungen zurücksetzen" returns them all to the defaults. They are kept with the profile.

### Fixes
- **Packages open the user's profile again**: the first dumango-browser package was a development build, which opens
  a profile of its own ("developer"), so bookmarks and settings seemed gone, though nothing was lost. Builds are
  releases by default now (`DUMANGO_RELEASE_BUILD`), CPack refuses to package a development build, and a test keeps
  the profile where earlier versions left it.
- **German everywhere**: the menus and dialogs Qt makes itself, such as the context menu of the address bar and other
  text fields (Rückgängig, Ausschneiden, Kopieren, Einfügen, Alles auswählen), the file and color dialogs and the
  dialog buttons, are German now, from Qt's own translations where the system has them and from the browser's
  otherwise, so on Windows too.
- The list of what the content blocker blocked scrolls when it is long, and a filter field finds a host in it once
  there are more than eight.

### Packages
- The packages are called **dumango-browser** now (`dumango-browser-2026.48.84-1.fc45.x86_64.rpm`, the `.deb` and the
  archives alike) and replace the earlier `ladybird` packages on installation (`Obsoletes`, `Replaces`). Their version
  is Dumango's own, set in one place (`DUMANGO_VERSION`) for every platform: year, week of the year and a running
  number.

### Service workers, stage 2
- **Controlled pages and fetch events**: a page loaded in the scope of a registration with an active worker is
  controlled by it (`navigator.serviceWorker.controller`), and its requests go to the worker as a `fetch` event
  (`FetchEvent` with `request`, `clientId` and `respondWith()`). The worker answers with a `Response` of its own or
  from `caches`, a rejected or non-`Response` answer is a network error, and without `respondWith()` the request goes
  to the network. A worker that no longer runs is started again for the request.
- Not yet: navigations do not go through the worker, and Cache Storage lasts only as long as the worker runs; both
  follow with stage 3, as offline web apps need them.

### Service workers, stage 1
- A registered service worker now really runs: `navigator.serviceWorker.register()` starts its script in a
  `ServiceWorkerGlobalScope`, fires `install` and then `activate` (`ExtendableEvent` with `waitUntil()`), and resolves
  with the `ServiceWorkerRegistration`. The `ServiceWorker` objects go through `installing`, `installed`,
  `activating` and `activated` with `statechange`, the registration fires `updatefound`, and
  `navigator.serviceWorker.ready` resolves once a worker is active. A worker whose `install` fails becomes
  `redundant`, and a first registration goes with it. `skipWaiting()` resolves.
- For now a service worker runs in the process of the page that registered it and lives as long as that process.
  Fetch handling, keeping registrations in the profile and the clients API follow in the next stages; until then
  the interfaces stay behind `--expose-experimental-interfaces`, so sites keep working as before.

### Password manager
- **Saves and fills in passwords**: after a sign-in form is submitted, the browser asks "Passwort speichern?" with the
  account and the site ("Speichern", "Nie für diese Website", "Nicht jetzt"), or offers to update a saved password
  that changed. Private windows save nothing. Only the top-level page of the site shown in the address bar counts,
  and the browser checks the site itself, so no frame can claim another site's passwords.
- Focusing the account or password field of a site with saved sign-ins opens a small list right below the field; the
  chosen account is filled in as if typed. Fields for a new password (`autocomplete="new-password"`) are left alone.
- Each password is sealed with AES-256-GCM. Its key lives in the system keystore (Secret Service, DPAPI) like the one
  of the passkeys, or in a file only the user can read; `Passwords.json` holds no password in the clear and is
  readable by the user only.
- **Master password** (optional): set in the settings, it seals the keys of the passwords and the passkeys with a key
  derived by Argon2id (RFC 9106, 64 MiB, 3 passes, 4 lanes). It is never stored; a sealed check value tells a wrong one
  apart. With it, the keys leave the system keystore, and the browser asks for it once per session before a password
  or passkey is used. It is the fallback for systems without keystore and can be changed or removed again.
- The settings (Datenschutz und Sicherheit, "Passwörter") list all sign-ins with search, show or copy a password (the
  clipboard is cleared again after 45 seconds), delete one after a second click, and list the sites never saved for.

### Protection from phishing and malware
- **Dangerous pages are blocked before they load**: the browser keeps lists of known phishing and malware addresses
  on the device and checks each page a tab opens against them, whether it is typed, bookmarked or reached by a link.
  Nothing about the visited pages leaves the device. Addresses are compared in the manner of Safe Browsing: the host
  and up to four domains above it, each with the path, its leading directories and the query.
- Three free lists: **Phishing.Database** (active phishing domains, about 390,000), the **OpenPhish** community feed,
  and the online malware domains of **URLhaus** as the malware-filter project publishes them (abuse.ch itself hands
  out its exports only with a personal key since October 2026). Entries are kept as 64-bit hashes: the largest list
  loads in about 130 ms and takes about 8 MB.
- Optionally **Google Safe Browsing** checks each page too, with the user's own free API key (kept in the system
  keystore): the browser asks the v5 `hashes.search` method about 4-byte prefixes of SHA-256 hashes only, never about
  the address, caches the answers as long as Google says, and runs the check beside the load, so pages do not get
  slower; a hit stops the page with the warning.
- A blocked page shows a clear **warning page** in its place, which the browser opens itself, so no site can open or
  skip it. "Zurück in Sicherheit" goes back; "Diese Seite trotzdem öffnen" sits under "Details" and lasts until the
  browser quits.
- **"Als Phishing melden…"** in the site settings popover blocks the site on this device at once. Optionally it opens
  a public reporting service in a new tab, with the address in the clipboard: Phishing.Database (GitHub), Netcraft or
  Google Safe Browsing. Reports never block a site for others; only the review there does.
- The settings (Datenschutz und Sicherheit) have their own section: a switch, how many addresses the lists hold and
  when they were updated, "Jetzt aktualisieren", the Google key, and the reported sites, whose reports can be taken
  back.
- The lists are updated twice a day, only where automatic list updates are allowed, as for the filter lists; moved
  lists are followed over HTTPS.

### Passkeys
- **Sign in without a password**: sites can create a passkey with `navigator.credentials.create({ publicKey })` and
  sign in with it through `navigator.credentials.get({ publicKey })` (WebAuthn Level 3: `PublicKeyCredential`,
  `AuthenticatorAttestationResponse`, `AuthenticatorAssertionResponse`). The browser is its own platform authenticator
  with ES256 keys; `isUserVerifyingPlatformAuthenticatorAvailable()` is true.
- Before a passkey is created the browser asks "Passkey erstellen" with the site and the account; signing in asks which
  of the site's accounts to use. Declining, or a passkey the site already has for the account, rejects as the
  specification says (`NotAllowedError`, `InvalidStateError`).
- The relying party ID is checked against the origin (a registrable domain suffix, never a public suffix); frames of
  another site than their page get no passkeys, and private windows create none.
- The **passkey store** of each profile keeps the passkeys in `Passkeys.json` in the profile's data folder, each
  private key sealed with AES-256-GCM. It writes the WebAuthn formats (authenticator data, COSE key, attestation object
  of the format "none").
- **Manage passkeys** in the settings (Datenschutz und Sicherheit → Passkeys): every passkey with its site, account,
  the day it was created and last used; a passkey is deleted with a second click on its button. The dialog says
  whether the key of the passkeys is in the system keystore.
- The key that seals the passkeys is kept in the **operating system's keystore**: on Linux with the Secret Service
  (GNOME Keyring, KWallet and others, spoken to directly over D-Bus, no extra library), on Windows sealed with DPAPI to
  the user's login. A key file of an earlier version moves there and is overwritten and deleted. Only where no keystore
  is available does the key stay in a file only the user can read; a master password for that case follows with the
  password manager. Temporary, headless and WebDriver-driven browsers never touch the keystore.

### Back/forward cache
- Going **back or forward to a page of the same site** shows it at once, as it was left: the page is kept frozen in
  memory instead of being loaded and built again, so its scroll position, form input and script state are still there.
  It gets a `pageshow` event whose `persisted` is true, and the Navigation API sees the current history.
- The cache keeps the **three pages left most recently** in each tab, each for **ten minutes** at most; older ones are
  let go and load normally again.
- A page is only kept when that is safe: a top-level page of the web that finished loading, has no frames, no `unload`
  handler and no open WebSocket, and whose response did not say `Cache-Control: no-store`. Private windows keep
  nothing. Going back to a page of another site loads it as before.

### Reading list
- The reader view has a **"Zur Leseliste"** button that saves the article's text with the profile, so it can be read
  later **without a network connection**. A saved article shows "In der Leseliste ✓", and a click removes it again.
  Private windows offer no reading list.
- **`about:readinglist`** (menu Verlauf → "Leseliste anzeigen", or the "Leseliste" button in the reader view) lists
  the saved articles, newest first, with site, reading time and the day they were saved; a search field and the
  filters Alle, Ungelesen and Gelesen narrow the list. Articles can be marked read or unread and removed.
- A saved article opens in the reader view from the list and is marked read. Saving the same address again updates its
  text and moves it to the top. The list is kept in `ReadingList.json` in the profile's data folder.
- Pictures in a saved article still come from the network.

### Content blocker
- **Faster updates while pages load**: when a page adds elements that call for more of the blocker's cosmetic rules,
  only that document's style is rebuilt, not that of every frame of the tab.
- When the filter lists change or blocking is switched on or off for a site, each document builds its blocking style
  again and is **restyled only if it changed**, so pages of other sites and pages without blocking stay untouched.
- The **block log** in the site settings popover ("Auf dieser Seite blockiert") counts the requests per host and kind
  and names the kinds in German (Skript, Bild, Schrift, Medien, …).
- A blocked host can be **allowed on this site** right from the log ("Erlauben"). The exception is kept as a rule
  `@@||host^$domain=site` among the custom filters, so it shows up in the settings; hosts allowed on the site stay
  listed in the log and can be blocked there again.

### Site data
- **Manage site data** in the settings (Datenschutz und Sicherheit → "Website-Daten verwalten"): a list of every site
  with its number of cookies, how much it stored and the total size, with a search field. The data of a site, or of
  every site shown, can be deleted; deleting several sites asks once more on the button.
- Deleting the data of a site, from this list or from the site settings popover, now also empties what its open pages
  keep in **Cache Storage**, in every process of the tab, besides its cookies and its local and session storage.
- **Faster cookie lookup**: the cookie jar keeps an index by domain and partition, so a request only looks at the
  cookies of its host and its parent domains instead of every stored cookie.

### Connection security
- The **certificate details** open inside the site settings popover instead of a window of their own, so the desktop
  no longer shows a notification that a window asks for attention. A back arrow leads to the site again.
- They have a new, compact look: a softly colored banner names the state first (green for a valid certificate, amber
  for one you accepted, red for an expired one), the details follow in a tight grid with muted labels, the validity
  shows the dates and how many days are left, and the fingerprint has a small "Kopieren" link of its own.
- The site settings popover (button before the address) now says how the connection is secured: "Verbindung ist
  sicher", "Verschlüsselt · Zertifikat von dir akzeptiert", "Verbindung ist nicht sicher" or "Unverschlüsselt · als
  vertrauenswürdig markiert".
- For a secure page it shows the **certificate**: a row "Zertifikat ist gültig" opens the details – issued to and by,
  valid from and until, the names it is valid for and the SHA-256 fingerprint, which can be copied.
- A site without encryption, such as a NAS or router in the home network, can be **marked trusted for good**
  ("Als vertrauenswürdig markieren"). The "Nicht sicher" warning in the address field then no longer shows for this
  host and port; the connection itself stays unencrypted.
- A certificate accepted from the certificate warning can be **trusted for good** ("Zertifikat dauerhaft vertrauen").
  Before, it was trusted only until the browser quit. Private windows keep nothing for good and offer neither switch.

### Tab groups
- Tabs can be put in **groups with a name and a color** (nine colors): tab context menu → "Zu Gruppe hinzufügen" with
  a new or an existing group, and "Aus Gruppe entfernen". A group's tabs always sit side by side; a tab dragged in among
  them joins the group, one dragged away leaves it, and a tab opened from a grouped tab joins its group. Pinned tabs
  belong to no group.
- **Horizontal tabs** show a chip with the group's name before its tabs and a line in its color under them. **Vertical
  tabs** show a header row with a color dot, the name and a chevron, and a bar in the group's color beside its tabs; the
  collapsed sidebar shows a short bar per group.
- A click on the chip or header **collapses** the group to its chip (with the number of its tabs) and opens it again.
  The current tab never hides: collapsing its group selects the next tab outside it, and a tab of a collapsed group that
  becomes current opens its group.
- The chip's context menu edits the group (name and color, applied as you type), opens a new tab in it, collapses or
  expands it, ungroups its tabs or closes the whole group.
- Groups, their names, colors and whether they are collapsed are saved with the session and **come back after a
  restart** when the previous session is restored.

### Bookmarks
- **Find duplicate bookmarks** in `about:bookmarks` (menu "…"): bookmarks that lead to the same page are grouped (a
  `#fragment` does not make another page). For each page you pick the bookmark that stays, by default one with a title
  and of those the oldest; the preview strikes through what goes, with folder and date for each. Merging removes the
  others at once, and a kept bookmark without a title takes the title of one that goes.
- **Drag and drop in the folder panel** of `about:bookmarks`: folders can be dragged into other folders or above and
  below them. A folder cannot be dropped into one of its own folders.
- The bookmarks menu panel opens faster with large collections: favicons are decoded only once their rows are shown,
  and decoded favicons are reused the next time the panel opens.
- A folder without a title reads "(ohne Titel)" in every list of `about:bookmarks`.

### Branding
- Reworked logo: a fuller, wider mango with the typical mango tip, a soft shadow and a slimmer orbit, so it reads well
  from 16 px up. All app icons (Qt window icons, private window icon, about pages, freedesktop, macOS) are regenerated
  from it.
- The desktop entry has German names, a description and useful search keywords; the "New Window" action reads
  "Neues Fenster".

### Fixes
- An address of a device in the home network typed **without `https://` but with the port of its HTTPS interface**,
  such as `192.0.2.10:5001` for a NAS, now opens over HTTPS. Before, the browser guessed HTTP for private addresses
  and the device answered "400 Bad Request – The plain HTTP request was sent to HTTPS port", which marking the site
  trusted could not change. Ports that keep HTTPS: 443, 4443, 5001, 7443, 8006, 8443, 8920, 9090, 9443 and 10443.
- **Closing the browser is faster**: when a window closes, the tabs whose pages have a `beforeunload` handler are asked
  where they are instead of being selected one after another, which showed and painted each of them first. With a
  restored session of many tabs the window now closes in a few hundredths of a second instead of about half a second.
  A tab whose page does ask the user is selected when its prompt comes up.
- A screenshot taken right after the browser starts, before the GPU compositor is connected, now waits for the
  compositor instead of failing.
- Fixed a WebContent crash when leaving fullscreen while the tab's top-level page lives in another process (site
  isolation). Leaving fullscreen now reaches every process of the tab, so a fullscreen cross-site iframe exits too.
- The MCP server snapshot no longer uses what was typed into a field (passwords included) as its label; fields are
  named by their labels, ARIA attributes or placeholder instead.
- The MCP server start limit holds even when the WebDriver prints no complete line, and a failed session start no
  longer leaves the WebDriver process behind.
- The content blocker no longer hides an image inside `<picture>` because another element uses the same blocked
  source.
- The "Delete cookies of this page" dialog states that it covers the cookies sent to this address, not all cookies of
  the site.
- Ctrl+click in the bookmarks panel opens the bookmark in a background tab, like a middle click.

### Accessibility
- The Orca screen reader script works with Orca 51 (Fedora 45): its link and caret helpers patch the renamed Orca
  functions again, and structural navigation, Say All and flat review no longer fail on Orca's new arguments.
- With Orca 51, structural navigation on web pages speaks again (the scroll helper now hands back the object Orca
  presents), the caret context no longer fails on Orca's changed arguments, and Say All reads link text inside
  paragraphs again.

### Documentation
- The README build guide works from a fresh clone: Fedora packages (including `rpm-build`), Rust, building with
  `Meta/ladybird.py`, installing the RPM, updating and uninstalling.
- Feature names in the README table no longer wrap.

### Repository
- Removed the GitHub-only parts of upstream: `.github/` (workflows, CODEOWNERS, funding links and an issue template that
  pointed to Ladybird's Discord) and `.devcontainer/` (which cloned upstream Ladybird), along with the workflow linter.
- `SECURITY.md`, `CONTRIBUTING.md`, `ISSUES.md` and the code of conduct now describe Dumango Browser on Codeberg.

### Tests
- A new test serves a page over HTTPS with a self-signed certificate and over plain HTTP: it checks the certificate
  details, trusting the certificate for good from the settings, and marking the unencrypted site trusted, both in the
  popover and in the address field's warning.
- The accessibility bridge tests run on a private Xvfb display whenever Xvfb is installed, so no browser window shows
  up on the desktop during a test run and nothing on the desktop can take their focus. `--desktop` uses the current
  display instead.
- A new test drives tab groups through WebDriver test hooks: grouping, the chip, collapsing, moving, pinning and the
  restore of a session's groups; the session store tests cover saving groups.
- A new test covers finding, previewing and merging duplicate bookmarks and dragging folders in the folder panel.
- The MCP server test runs in CTest and checks that typed values stay out of the snapshot.
- The content blocker test covers images inside `<picture>`.
- The writing suggestion test predictions keep their original wording, which the renaming had changed.
- `test-web` stops with a clear message when its HTTP test server does not start, instead of failing hundreds of tests
  with unrelated network errors.
- The canvas text metrics test no longer depends on the system's emoji and CJK fallback fonts.
- The Wasm test runs from CTest without a `LADYBIRD_SOURCE_DIR` environment variable.
- The accessibility bridge tests use the German menu names, and all Orca tests pass against Orca 51.

## Dumango 1.0 – 2026-11-27

### Branding
- New name: Dumango Browser everywhere in the interface, in messages and in window titles, with a new mango logo for the application, about pages, desktop entry and macOS bundle.
- Desktop entry, AppStream metadata and packages describe Dumango as a modern, fully open source fork of Ladybird.
- Internal identifiers (binary name, app ID, profile directories) are unchanged, so existing profiles keep working.

### New features
- **Reader view.** Pages with an article get a reader icon in the address bar (also View → Reader View, the page
  context menu or Ctrl+Alt+R). `about:reader` shows title, site, author, reading time and the article in calm
  typography, with light, sepia and dark themes and seven font sizes. The article is rebuilt from text and a small set
  of elements, so scripts, styles and event handlers never come along; a Content Security Policy only allows images.
- **HTTPS-only mode** (Settings → Privacy → Websites, off by default). `http://` navigations are upgraded, including
  after redirects. Local names, IP addresses and non-default ports are left alone. When a site has no HTTPS, the new
  page `about:https-only` offers to go back or to load the site over HTTP until quit.
- **Blocked request counter.** The site settings button in the address bar shows how many requests were blocked on
  the page.
- **Content blocker exceptions** can be added by hand in `about:settings`.
- **Recently closed** submenu in the History menu with the last ten closed tabs and windows.
- **Clear site data…** in the site popover removes cookies (including partitioned ones), localStorage and
  sessionStorage for the site and its subdomains, then reloads.
- **Delete cookies of this page…** in the tab context menu lists the cookies first and deletes exactly those.
- **Modern bookmarks menu.** Searchable, scrollable tree with favicons and folders instead of nested submenus, also used
  for folders and the overflow arrow of the bookmarks bar.
- **Certificate name mismatch.** A valid certificate issued for another name (for example a NAS opened by its local IP)
  now shows the certificate warning with "Trust anyway" instead of an unreachable page. The exception is limited to
  that certificate, host and port and lasts until quit.
- **Codeberg integration.** "Report a bug" opens a prefilled issue in the Dumango Browser repository on Codeberg.
  Crash reports and website problem reports are no longer posted to a report server; they open as prefilled issues
  with all technical details, which the user reviews and files there.
- **Own update check.** New versions are found through `Meta/releases.json` in the Codeberg repository, and the release
  notes link to Codeberg releases.
- **MCP server** (`Meta/ladybird-mcp.py`) to automate the browser over WebDriver with a throwaway profile.

### German user interface
- Menus, context menus, dialogs, tooltips, the settings page and the about pages are translated into German.

### Security
- Fixed a sandbox escape: a document whose sandbox forbids scripts could run script through a `javascript:` link in a
  popup that escapes the sandbox. The navigation now honors the sandbox flags of its initiator, like other browsers.
- `--disable-sandbox` is only compiled in with the new CMake option `LADYBIRD_ALLOW_SANDBOX_DISABLE` (on for debug and
  sanitizer builds, off for release builds).
- Additional sandbox WPTs are imported with their resources and pass.

### Fixes
- The content blocker hides blocked `iframe`, `img`, `embed` and `object` elements, so they no longer leave empty ad
  areas. Several elements with the same blocked source are all hidden.
- The content blocker stylesheet is rebuilt after a rule change even when a list has no cosmetic rules, and is built in
  a single pass over the document.
- `Accept-Encoding` uses the common browser order and only lists encodings the bundled curl can decode. This avoids
  broken responses cached by some servers for the curl default.
- `Cache.matchAll()` rejects in a task with an execution context instead of outside of one.
- Fixed static position of a fixed positioned element after its relatively positioned ancestor moves.
- Bookmark HTML export writes complete character references; import skips `place:` pseudo bookmarks and reports how
  many bookmarks were imported.
- Closing a window no longer fully loads restored but unloaded tabs just to ask about `beforeunload`.
- Closing the bookmarks panel can no longer loop forever on a popup that stays open.
- Fixed a crash when a bookmarks menu action had no tooltip.
- Site popover links are no longer cut off.
- The welcome page logo is no longer squashed.
- The "Ladybird menu" button tooltip and accessible name follow the new branding.
