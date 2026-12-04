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

## Not changed

- A canvas that draws before its page process is connected to the Compositor loses what it drew until it draws again
  (seen in WebDriver sessions in the first one to three seconds). Its fix touches how page processes connect to the
  Compositor and is left for its own change.
- Readbacks and `putImageData()` create a shared buffer each time; reusing them would save some more per canvas.
