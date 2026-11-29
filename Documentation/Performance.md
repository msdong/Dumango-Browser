<!--
Copyright (c) 2026-present, the Dumango Browser developers.

SPDX-License-Identifier: BSD-2-Clause
-->

# Performance measurements

How the performance work of versions 2026.48.92 to 2026.48.102 was measured, and what came out. All numbers come from a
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

## Not changed

- Nothing measured is left open at the moment.
