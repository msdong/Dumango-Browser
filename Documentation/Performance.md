<!--
Copyright (c) 2026-present, the Dumango Browser developers.

SPDX-License-Identifier: BSD-2-Clause
-->

# Performance measurements

How the performance work of versions 2026.48.92 to 2026.48.120 was measured, and what came out. All numbers come from a
release build on Linux (Fedora 45), with a fresh profile unless said otherwise, and are meant for comparing versions on
the same machine, not as absolute figures.

## How to measure

- **Start of the first window:** start the browser under Xvfb with an empty profile (`XDG_CONFIG_HOME`,
  `XDG_DATA_HOME` and `XDG_CACHE_HOME` pointing to fresh directories) and print the time from the start of `main()` to
  the first turn of the Qt event loop. Repeat a few times; the first run after a build is slower, as files are read
  from disk.
- **Engine statistics:** start WebDriver with `--stats-log-dir=/absolute/path`, as [StatsLog.md](StatsLog.md)
  describes, load pages and scroll through them, and read the `gc` events of the WebContent processes, their
  `rendering.update_duration_us` samples and the `frame` events of the Compositor.
- **Single functions:** wrap the call in `MonotonicTime::now()` and print the difference while measuring; such lines
  are not committed.

## Results

| What | Before | After | Version |
| --- | --- | --- | --- |
| First window ready (fresh profile) | about 560 ms | about 280 ms | 2026.48.92 |
| Building the first window | about 370 ms | about 50 ms | 2026.48.92 |
| Loading the phishing lists at the start (about half a million hosts) | 145 ms | 66 ms | 2026.48.93 |
| Address field search over 50,000 history entries | 55 ms | 12 ms | 2026.48.97 |
| Longest wait for a cache entry another request writes | 30 s | 10 s | 2026.48.98 |
| Wake-ups for hidden tabs while memory is free | every 5 s | every 30 s | 2026.48.99 |
| Saving a changed cache | whole cache | only new responses | 2026.48.100 |
| Decoded video frames held ahead in 4K | up to about 400 MB | at most 128 MB | 2026.48.101 |
| New tab clock | every 10 s in every tab | once a minute, only while seen | 2026.48.102 |
| Loading the phishing lists at the start, from their index (about 390,000 hosts) | 51 ms | 2 ms | 2026.48.112 |
| Content blocker in each new tab process (four default lists, 4.8 MB of rules) | about 100 ms | about 1 ms | 2026.48.111 |

Loading and scrolling Wikipedia, Spiegel, GitHub and Focus with the engine statistics on showed garbage collection
pauses of about 13 ms at most, and rendering updates of 12 ms at the 95th percentile; the longer ones, up to 133 ms,
came while pages loaded, not while they scrolled. No change was needed there.

## Comparison of 2026.48.118 and 2026.48.120

The same benchmark ran against both installed versions: the start of the window under Xvfb, eight times with a fresh
profile and eight times with the one before, then loading, scrolling and ten tabs in a headless Wayland session
(mutter) through WebDriver, with the engine statistics on, and idle without them. Memory is the proportional set size
(PSS) of all the browser's processes.

| What | 2026.48.118 | 2026.48.120 |
| --- | --- | --- |
| First window ready, fresh profile (median) | 583 ms | 373 ms |
| First window ready, existing profile (median) | 548 ms | 487 ms |
| Light page loaded (median of 12) | 59 ms | 60 ms |
| Page with 1,500 rows loaded (median of 12) | 119 ms | 130 ms |
| Memory with one light page open | 449 MB | 340 MB |
| Memory with ten tabs open | 643 MB | 523 MB |
| Memory idle, without engine statistics | 357 MB | 238 MB |
| Garbage collection pause (longest) | 13.4 ms | 16.3 ms |
| Frames apart while scrolling with requestAnimationFrame (95th percentile) | 17.5 ms | 17.4 ms |

A first run of the benchmark for 2026.48.120 measured page loads about twice as long; a second run, with nothing else
on the machine, measured them as above, so the first one is not counted. The pages load as fast as before, and the
browser needs a quarter less memory, most of it in the website processes and the compositor.

## Speedometer 3.1 and MotionMark 1.3.1 (2026-12)

A user's run of both benchmarks (Speedometer 3.1 score 8.3; MotionMark with Images at 12.7 while Multiply, Leaves,
Paths and the canvas tests scored hundreds to thousands) was followed up with a release build and a fresh test profile
in WebDriver, sampling the main threads of WebContent and the Compositor with `eu-stack` while single tests ran.

- **MotionMark Images** reads, changes and writes back the pixels of many small canvases every frame. Two thirds of
  the page's time was a synchronous readback in the Compositor, which waited for the GPU each time (Skia's
  `readPixels` with a forced sync). A canvas read back for the third time now draws in memory, as Chrome and Firefox
  do. With 50 canvases of 50 × 50 pixels: 24 ms per frame before, 17–19 ms after; the rest is the script itself and a
  shared buffer for every readback and every `putImageData()`.
- **Speedometer 3.1:** TodoMVC-jQuery (408 ms) stands out, but its time spreads over JavaScript in the JIT, event
  dispatch, `innerHTML` parsing into new nodes, attribute changes and forced layouts; no function takes more than a
  few percent. The other tests look alike. Nothing was changed.
- **MotionMark Multiply** (thousands of rotating, recoloured elements) spends its time in inline style changes, style
  updates and layout on parallel threads; also nothing to change without a deeper rework of the engine.

## Dumango, Firefox and Brave compared (2026.48.185)

`Meta/browser-benchmarks.py --runs 5` ran Speedometer 3.1, JetStream 3 and MotionMark 1.3.1 five times in each browser
with a fresh profile every time, on cores 0–15 of a 24-thread x86_64 machine (Fedora 45, Firefox 161, Brave 1.100),
Dumango 2026.48.185 from a release build. Medians, with the spread as the coefficient of variation:

| Suite | Dumango | Firefox | Brave |
| --- | --- | --- | --- |
| Speedometer 3.1 | 8.44 (6.4 %) | 18.41 (14.0 %) | 27.58 (6.2 %) |
| JetStream 3.0 | 64.0 (4.1 %) | 156.7 (15.3 %) | 251.4 (4.1 %) |
| MotionMark 1.3.1 | 799 (14.5 %) | 556 (7.7 %) | 1716 (4.8 %) |

Dumango reaches 46 % of Firefox in Speedometer, 41 % in JetStream and 144 % in MotionMark. The subtests furthest
behind the best other browser: JetStream raytrace-private-class-fields (2 %), doxbee-promise, async-fs and
doxbee-async (3 % each), raytrace-public-class-fields, OfflineAssembler and UniPoker (7 % each); MotionMark Images
(9 %); in Speedometer all TodoMVC tests alike at 24–29 %.

What 2026.48.186 changed for them, measured in the `js` shell (JetStream workloads, medians of alternating runs on
cores the benchmark did not use) and in the browser:

| What | 2026.48.185 | 2026.48.186 |
| --- | --- | --- |
| raytrace-private-class-fields | 8.3 s | 3.4 s |
| raytrace-public-class-fields | 1.93 s | 1.21 s |
| OfflineAssembler | 4.65 s | 2.93 s |
| UniPoker | 2.20 s | 1.61 s |
| doxbee-promise | 5.66 s | 4.05 s |
| async-fs | 4.43 s | 4.17 s |
| 12,000 `putImageData()` on 50 × 50 canvases | 370 ms | 121 ms |

Still open, with their causes found:

- **richards-wasm** (8 % of Firefox) calls a tiny WebAssembly export millions of times. A call from JavaScript costs
  55–90 ns; most of it is entering the WebAssembly engine through its interpreter's entry code before the compiled
  function runs. Calling compiled WebAssembly directly from compiled JavaScript is a larger change of its own.
- **MotionMark Images** waits for `getImageData()`: each call asks the Compositor for the pixels and waits while it is
  busy drawing the frame. Serving it without that round trip needs the page process to keep the pixels itself.
- **Speedometer** spreads its time over JavaScript, DOM changes, style and layout without a single hot spot.

## Dumango, Firefox and Brave compared (2026.48.187)

The same comparison with three runs per browser and suite, Dumango 2026.48.187 from its release build, Firefox 161 and
Brave 1.100, on cores 0–15 with nothing else running. Medians, with the spread as the coefficient of variation:

| Suite | Dumango | Firefox | Brave |
| --- | --- | --- | --- |
| Speedometer 3.1 | 9.01 (4.7 %) | 19.79 (10.2 %) | 26.73 (4.3 %) |
| JetStream 3.0 | 66.7 (1.0 %) | 159.1 (1.8 %) | 245.8 (4.5 %) |
| MotionMark 1.3.1 | 765 (18.9 %) | 554 (19.3 %) | 1742 (2.0 %) |

Against 2026.48.185, Dumango gained 7 % in Speedometer (8.44 → 9.01) and 4 % in JetStream (64.0 → 66.7); MotionMark
stays within its spread. Relative to Firefox that is 46 % in Speedometer, 42 % in JetStream and 138 % in MotionMark.
raytrace-private-class-fields rose from 2 % to 4 % of the best other browser, raytrace-public-class-fields from 7 % to
10 %, MotionMark Images from 9 % to 12 %, and OfflineAssembler and UniPoker left the list of the subtests furthest
behind. Still furthest behind: doxbee-promise (3 %), async-fs, doxbee-async and raytrace-private-class-fields (4 %
each), WSL (9 %); MotionMark Images (12 %); in Speedometer the TodoMVC tests at 24–32 %.

A first attempt of this comparison ran while another test suite and a Windows build kept the machine busy; its
results were 20–85 % lower for Dumango and were discarded. Comparisons only mean something on an otherwise idle machine.

## Dumango after the promise work (2026.48.189)

Speedometer 3.1 and JetStream 3 with three runs each, from a build of the changes for 2026.48.189 (RelWithDebInfo), on
cores 8–23 with nothing else running. Firefox and Brave as in the comparison above.

| Suite | 2026.48.187 | 2026.48.189 |
| --- | --- | --- |
| Speedometer 3.1 | 9.01 (4.7 %) | 8.94 (2.9 %) |
| JetStream 3.0 | 66.7 (1.0 %) | 66.8 (0.5 %) |

The totals stay within their spread, while the subtests the work aimed at rose: doxbee-promise from 21.3 to 33.2
(+55 %), async-fs from 17.8 to 24.0 (+35 %), doxbee-async from 55.3 to 64.5 (+16 %). Other subtests moved within their
usual spread (Babylon, for example, ranges from 216 to 321 between runs). These three subtests are 3 of 64 in
JetStream, so the total barely moves; closing the gap needs larger changes, ordered by benefit for the effort:

1. **Style and layout invalidation** by class, id and attribute and only for the subtrees concerned, and a faster path
   for parsing `innerHTML` fragments (47 % of TodoMVC-jQuery). All TodoMVC tests sit at 24–32 % of Firefox.
2. **A generational garbage collector** with a nursery for short-lived objects. Today every collection marks and
   sweeps the whole heap, and sweeping misses the cache on every dead cell. The write barrier hook already exists.
3. **Inlining and escape analysis** in the optimizing JIT, with fuzzing of deoptimization before every release.
4. **Calls between compiled JavaScript and compiled WebAssembly** without the interpreter's entry code (richards-wasm),
   and JSPI.

## Profile-guided build, direct WebAssembly calls and faster await (2026.48.193)

JetStream 3 in the browser, alternating runs of the release builds of 2026.48.192 and 2026.48.193 on cores 0–15 of an
otherwise idle machine; 2026.48.193 is the first release built with link-time and profile-guided optimization
(`LADYBIRD_PGO`, `Meta/pgo-train.py`):

| Suite | 2026.48.192 | 2026.48.193 |
| --- | --- | --- |
| JetStream 3.0 (2 runs each) | 64.7, 65.7 | 67.4, 68.5 |
| Speedometer 3.1 (1 run each) | 8.96 | 9.27 |

The subtests the work aimed at rose most: async-fs +77 %, richards-wasm +40 %, doxbee-async +30 %,
raytrace-private-class-fields +22 %, OfflineAssembler +17 %, regexp-octane +11 %. The other subtests moved within
their usual spread (±9 % between two runs). Most of JetStream's time is spent in code the JIT generates, which the
profile-guided build of the C++ code does not change; it helps the engine's own code (DOM, style, layout, the
interpreter and the runtime functions). In the js shell, a call from JavaScript into a compiled WebAssembly function
takes about 40 ns instead of 66–71 ns.

Still open: JSPI (needs separate native stacks scanned by the garbage collector while suspended, on Linux and Windows),
inline caches beyond the existing monomorphic, polymorphic and megamorphic ones (profiles of the workloads furthest
behind show few cache misses; their time goes to the regular expression engine, generators and iterators, and the
garbage collector), and the items listed under 2026.48.189.

## `#x in obj`, microtasks without allocations, and where style time goes (2026.48.195)

Release builds (link-time and profile-guided optimization) of 2026.48.194 and 2026.48.195 on cores 0–15 of an otherwise
idle machine:

| Suite | 2026.48.194 | 2026.48.195 |
| --- | --- | --- |
| Speedometer 3.1 (2 runs each) | 9.32, 9.62 | 9.83, 9.83 |
| JetStream 3.0 (1 run each) | 68.0 | 67.3 |

JetStream moves within its spread: the subtests that fell most in the single run (UniPoker, validatorjs, web-ssr,
json-parse-inspector, gaussian-blur) gave the same results for both versions in two more runs each, while
doxbee-promise rose in every run (42.1 and 42.2 against 49.9 and 47.9, +15 %), from promise jobs that no longer
allocate a GC function each. In the js shell, 20 million `#x in obj` checks on two shapes take 45 ms instead of 397 ms.

Style was looked at first: a sampling profile of Speedometer's TodoMVC-jQuery with the development build shows style
updates at about 3 % of the time (style invalidation already works by class, id, attribute and subtree, with an
ancestor Bloom filter for selector matching), layout at about 4 %, and parsing `innerHTML` fragments at 31 %. Over all
of Speedometer, style updates take 2–3 %. A faster path for fragment parsing is the larger lever for TodoMVC.

## Class fields in the constructor's bytecode (perf-engine)

js shell, JetStream subtests run standalone (40 iterations, average without the first, cores pinned):

| Subtest | Before | After |
| --- | --- | --- |
| raytrace-private-class-fields | 160 ms | 93 ms |
| raytrace-public-class-fields | 66 ms | 51 ms |

The constructor of a class without a base class now runs `InitializeInstanceElements` as its first instruction, so the
JIT inlines it like any other function and allocates the object with its fields and private methods in one step.

`String.prototype.match` with an unchanged RegExp skips the call of `RegExp.prototype[Symbol.match]` and the flags
string: 200,000 failed matches take 13 ms instead of 34 ms, and JetStream OfflineAssembler 99 ms instead of 149 ms per
iteration (UniPoker 39.5 instead of 42.7 ms).
Match results keep their named properties in the array's cell (an array size class with room for four values), which
saves the storage allocation of every successful match: 200,000 hits of `/^x/.exec()` take about 12 % less time
(measured on a loaded machine against the previous build).

Regular expressions get the set of characters a match can start with (through alternatives, optional parts and loops),
and `test()` with `g` or `y` no longer makes a result array. One million failing sticky `test()` calls of the js-tokens
punctuator pattern take 94 ms instead of 238 ms (V8: 19 ms); JetStream js-tokens takes 81 ms instead of 97 ms per
iteration in the js shell.

## Large objects, DOM accessors in inlined functions and spread (2026-12-17)

Measured with a RelWithDebInfo build against the same build of the previous commit, on a loaded machine (nightly
fuzzing), so only large differences count.

| Workload | Before | After |
|---|---|---|
| JetStream gbemu, js shell, warm ms per iteration | 135 | 36 |
| JetStream threejs, js shell | 209 | 127 |
| UniPoker, Basic, js-tokens | 36.2 / 15.9 / 70.5 | 36.0 / 16.4 / 73.0 (noise) |
| Writing a property of an object with 130 properties, new objects, ns | 21 | 3.5 |
| 20,000 instances with 130 properties, peak RSS | 286 MB | 110 MB |
| `firstChild` in an inlined function, ns (Firefox 6) | 68 | 5 |
| `className` set in an inlined function, ns (Firefox 120) | 193 | 119 |
| `{x, ...o}` / `{...o, ...p}` / `{...instance}`, ns | 273 / 245 / 145 | 66 / 114 / 38 |
| `f(...a)`, ns | 125 | 105 |
| Speedometer 3.1, main-thread instructions of the page process (two runs each) | 226.6 G | 225.2 G |

Measured one size per script, new objects stay at 3.5 to 5.5 ns per store up to 512 properties (before: 22 to 39 ns
from 65 properties on); beyond 512 they become dictionaries as before (27 instead of 44 ns at 520, as fewer
dictionaries are built on the way). In the Speedometer profile the setter time under `put_by_id`
is mostly `innerHTML` itself, and `call_other_function_from_jit` (13 % of the main thread) is the native DOM methods'
own work.

## Rest parameters in compiled code (2026-12-27)

js shell, three million calls each, two builds of the same commit run in turns on a quiet core, median:

| Pattern | Before | After |
|---|---|---|
| `f(...a)` that reads `a[i]` and `a.length` | 220 ms | 80 ms |
| `f(...a) { return g(...a) }` | 505 ms | 429 ms |
| `f(...a) { return g.apply(this, a) }` | 401 ms | 269 ms |
| calls that are not inlined (several targets) | 239 ms | 181 ms |

An inlined function with a rest parameter allocates the array from the values the call passes; a compiled one copies
them from its frame in one step. Forwarding the array to another function still goes through the generic call.

Tried without a gain, and so not done: prefetching the next cells while sweeping, and compiling functions after 200,
100 or 50 instead of 400 calls (JetStream subtests stay within the noise, but for the first iterations of
stanford-crypto-aes).

## Computed class fields in compiled code (2026-12-27)

js shell, two builds run in turns (three to five rounds, cores pinned, medians):

| Workload | Before | After |
|---|---|---|
| JetStream raytrace-public-class-fields, average iteration | 41 ms | 24 ms |
| the same with the one computed field moved to the constructor, for comparison | 25.5 ms | |
| JetStream raytrace-private-class-fields, score | 100 % | 125 % |
| 1 M objects, five fields, one from a static property | 89 ms | 1 ms (never allocated) |
| 1 M objects with `list = []; map = {}; n = 0` | 140 ms | 10 ms |
| 1 M objects with a private list and an arrow function that uses `this` | 270 ms | 185 ms |

The other JetStream subtests stay within the noise. `InitializeInstanceElements` keeps in two registers which element
is next, so that exits from an inlined initializer continue with the remaining fields.

## Resuming generators (2026-12-27)

js shell, two builds run in turns (cores pinned, medians):

| Workload | Before | After |
|---|---|---|
| `for (const x of generator())`, per value | 62 ns | 38 ns |
| two generators that map a third one, per value | 230 ns | 150 ns |
| spreading a generator of nine values, per value | 79 ns | 59 ns |
| JetStream lazy-collections, average iteration | 53 ms | 42 ms |
| JetStream js-tokens, average iteration | 75 ms | 65 ms |

A frame that continues in JIT code skips most of `run_executable()`, the code remembers the resume entry it found last,
and iterations recognize generators before they ask the next method for its realm. An explicit `generator.next()` still
creates its result object in the runtime and gains less (62 to 55 ns).

## Skipping positions where no match can start (2026-12-27)

js shell, two builds run in turns:

| Workload | Before | After |
|---|---|---|
| JetStream regex-dna, average iteration | 272 ms | 12 ms |
| tagcloud, instructions | 0.85 G | 0.67 G |
| regexp-octane, instructions | 1.30 G | 1.19 G |

Most of the matcher's time went to mispredicted jumps between its instructions, at positions where no match starts.
`LibRegex/Rust/src/start_filter.rs` follows the instructions of a pattern for up to eight code units and records in a
table of 256 bytes which ones can stand where; a search then needs one table lookup per code unit. Patterns that begin
with one or two literals still search for these first, many code units at a time. Unicode mode, line anchors and
patterns that match short texts only have no table.

Tried without a gain, and so not done: keeping the position in a CPU register over runs of single characters.

## Filling arrays of classes that extend Array (2026-12-27)

js shell, two builds run in turns:

| Workload | Before | After |
|---|---|---|
| `class M extends Array`: `new M(10)` and ten stores, per element | 139 ns | 33 ns |
| JetStream ML, average iteration | 203 ms | 156 ms |
| JetStream ML, instructions | 3.68 G | 2.97 G |

A store into a hole must make sure that no prototype has a setter or a read-only property for the index. The check only
knew the default chain (`Array.prototype`, `Object.prototype`). `branch_unless_hole_fillable_array()` now walks over the
prototypes of classes before it, and gives up at objects with indexed properties or with an answer of their own
(proxies, typed arrays, string objects).

## DataView accessors and more collection builtins through runtime helpers (2026-12-27)

js shell, two builds run in turns:

| Workload | Before | After |
|---|---|---|
| `DataView` accessors, per call | 28 to 33 ns | 8 to 11 ns |
| `Map.set`, `Set.add`, `Set.has`, per call | 23, 20, 17 ns | 19, 16, 14 ns |
| `WeakMap.get`, `WeakMap.has`, per call | 12 ns | 8 ns |
| JetStream sync-fs, average iteration | 64 ms | 58 ms |
| JetStream async-fs, average iteration | 76 ms | 72 ms |

They have a `HelperCall` (`LibJS/JIT/Rust/src/snapshot.rs`) like `Map.get` before. The DataView helpers are in
`LibJS/Rust/src/jit/data_view_helpers.rs`; they check the place once, against the view and the current size of the
buffer, and decline for everything the builtins convert or throw for.

## Doubles in compiled code (2026-12-27)

js shell, two builds, on a Zen 3 core:

| Workload | Before | After |
|---|---|---|
| n-body, 150 iterations, cycles | 7.64 G | 5.12 G |
| n-body, 150 iterations, instructions | 29.2 G | 19.4 G |
| JetStream raytrace, average iteration | 23.1 ms | 20.4 ms |
| JetStream navier-stokes, average iteration | 4.7 ms | 3.7 ms |
| JetStream ML, average iteration | 167 ms | 158 ms |

- `CheckNumber` compares twice the bits of a value, which drops the sign, with one constant that all doubles are below.
  `BoxFloat64` only tries the conversion to int32 where the low 22 bits of the mantissa are 0, as they are in every
  double with an int32 value. The other cases are in `LibJS/JIT/Rust/src/codegen/deferred_numbers.rs`, out of line.
- Branches are only padded to stay within 32-byte windows on the Skylake-derived cores with the JCC erratum
  (`CpuFeatures::wants_branch_windows`). On n-body the padding was 7 percent of the instructions.
- Tried without a gain: sweeping dead cells by their mark bits alone, without touching them. The cache misses move to
  the next allocation; raytrace, splay and doxbee-promise change by 0 to 2 percent.

## Profile-guided optimization of the Rust code (2026-12-28)

Since 2026.48.193 the released builds are optimized with a recorded profile, but its flags only reached the C++
compiler, while LibJS, LibRegex, the HTML parser, style and most of layout are Rust by now. `LADYBIRD_PGO` now covers
the crates as well: the instrumented build writes their profile next to that of the C++ code, `Meta/pgo-train.py`
merges it into `rust.profdata`, and the final build passes it to rustc.

In the browser, compared with the release build of 2026.49.16 on the same computer and taking turns: Speedometer 3.1 has
a mean of 10.23 instead of 9.04 (four runs each: 9.93, 10.00, 10.35, 10.62 and 9.05, 8.72, 9.21, 9.16), JetStream 3.0
84.4 instead of 73.2 (one run each). Counted over five iterations of Speedometer, the main thread executes 12 percent
fewer instructions and the other threads and processes 17 percent fewer. Both include the change to regular expressions
below.

Those runs recorded C++ and Rust in separate builds. A build that records both lost most of the profile of a page's
process: the kernel ended the process together with the browser (`PR_SET_PDEATHSIG`) while it was still writing, first
the C++ and then the Rust part. This also cut short the C++ profiles of earlier releases. Builds that record a profile now
leave that signal out. The released package of 2026.49.17, built with the complete profile, reaches 11.13, 11.13 and
11.31 in Speedometer 3.1, taking turns with 9.40, 9.41 and 9.46 for 2026.49.16, and 85.7 in JetStream 3.0 (one run)
instead of 76.8 and 77.0.

- The js shell alone, with a profile of JetStream's subtests: 56 subtests take 12 percent fewer cycles and 10 percent
  fewer instructions in the geometric mean, among them validatorjs 44, bigint-bigdenary 47, lazy-collections 28,
  UniPoker 27, js-tokens 22 and doxbee-async 22 percent fewer cycles. This includes the gain for js-tokens below.
- The names of Rust functions contain a hash of the settings of the cargo profile. If one of the two builds uses
  link-time optimization and the other does not, no function finds its counts, and rustc only warns. Both builds
  therefore always use the same settings for the crates.
- The folder of the checkout and the C++ compiler do not matter, so with `LADYBIRD_RUST_PGO=USE` and `LADYBIRD_PGO=OFF`
  a build with another C++ compiler can use the same Rust profile. The target triple does matter: a profile recorded on
  Linux does not fit a build for Windows.
- The libraries grow by about 1.5 percent.

## Patterns with the u and v flags (2026-12-28)

`Vm::run` had a loop without checks for surrogate pairs and backward matching, but only for patterns without the u or v
flag; tokenizers such as js-tokens use `\p{ID_Start}` and so the slow one. `run_forward` now is one loop for both kinds,
compiled once per kind and per type of input. Latin-1 strings hold no surrogates (`Input::MAY_HOLD_SURROGATES`), so
there the check goes away at compile time; in UTF-16 strings it is one comparison per character. Only lookbehinds run
the loop that can go backward. 120,000 random patterns with and without these flags gave the same matches as before.

In the js shell, JetStream's js-tokens takes 11 percent fewer cycles and its average iteration 122 instead of 138 ms.
regexp-octane, OfflineAssembler and UniPoker stay the same.

## Not changed

- A canvas that draws before its page process is connected to the Compositor loses what it drew until it draws again
  (seen in WebDriver sessions in the first one to three seconds). Its fix touches how page processes connect to the
  Compositor and is left for its own change.
- Readbacks and `putImageData()` create a shared buffer each time; reusing them would save some more per canvas.
