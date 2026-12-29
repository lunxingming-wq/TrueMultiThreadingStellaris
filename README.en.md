# Stellaris True Multi-Threading & Main-Thread Engine Optimizer (Community 1227c)

![Stellaris v4.6.2 (9281)](https://img.shields.io/badge/Stellaris-v4.6.2%20(9281)-blue)
![Platform Windows x64](https://img.shields.io/badge/Platform-Windows%20x64-0078D6)
![Engine 35+ C++20/AVX2 Modules](https://img.shields.io/badge/Engine-35%2B%20C%2B%2B20%20%2F%20AVX2%20Modules-success)
![Tests 54/54 Suites PASS](https://img.shields.io/badge/Tests-54%2F54%20Suites%20PASS-brightgreen)
[![License MIT](https://img.shields.io/badge/License-MIT-blue)](LICENSE)

[中文首页](README.md) · [中文使用指南](README.zh-CN.md) · [Community source][community] · [Original plugin][up]

> **Zero pops deleted. Zero AI lobotomized. Zero science-ship automation disabled. Zero changes to game rules or saves.**
>
> A native **C++20 / AVX2 / MASM64 runtime engine optimizer** (`35+` modules, `54/54` C++ test suites, `1,112` CPU topology assertions) combining the full upstream [tom63001][up] **Stage 3A–9 multi-threading foundation** with **16 new community main-thread, month-edge `.01`, heavy-mod loading, and crash-fix breakthroughs**. In an **8-run 4-way benchmark on a year-2857, 58-mod late-game save**, the downloadable **community `1227c` preview 1** ZIP cut one game year from **`125.73 s` (no plugin) → `77.14 s` (upstream `v1.2.0` default) → `37.87 s` (`3.32×` / `+232.0%` vs. no plugin, `2.04×` vs. upstream default)**, slashed month-start `.01` day time by **`71.7%` (`978.1 → 276.5 ms`)**, and cut `>150 ms` frame gaps by **`93.4%` (`98.5 → 6.5/yr`)**—verified across **hundreds of millions of zero-diff in-game shadow checks**. Drop 2 files next to `stellaris.exe` to enable; remove them to revert cleanly.

**[⬇ Download community 1227c preview 1 for Windows x64](https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/releases/download/community-1227c-preview.1/Stellaris-MT-1227c-preview1-win64.zip)** · [Release & checksums](https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/releases/tag/community-1227c-preview.1) · [4-way late-game report](LATE-GAME.zh-CN.md) · [Source & build guide](https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/tree/community-1227c) · [Verification](https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/blob/community-1227c/VERIFICATION.md)

## Flagship 4-Way Late-Game Benchmark (Year 2857, 58 Mods, Public Download ZIP)

Eight valid runs (2 per setup, reversed order, 2,880 daily points, 22,051 DXGI frame gaps) on the exact same year-2857 single-player save with 58 mods (`2857.03.01 → 2858.03.01`, 360 days) on **i5-13490F, 32 GB, RTX 3060, Windows 11, Stellaris `4.6.2 (9281)`**:

| Setup (2-run mean) | 360 days ↓ | Speedup vs. no plugin | Month-start `.01` day ↓ | `>150 ms` gaps / yr ↓ | `>200 ms` / `>250 ms` / yr ↓ | P99 / Max gap ↓ |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| No multithreading plugin | 125.73 s | Baseline (`1.00×`) | 978.1 ms | 98.5 | 25.0 / 2.0 | 177.8 / 364.6 ms |
| Upstream `v1.2.0` defaults | 77.14 s | `+63.0%` (`1.63×`) | 680.6 ms | 19.5 | 11.5 / 9.0 | 127.9 / 405.1 ms |
| Upstream `v1.2.0` + preset `G` | 66.38 s | `+89.4%` (`1.89×`) | 667.4 ms | 22.0 | 16.0 / 13.5 | 201.1 / 788.1 ms |
| **Community `1227c` preview 1** | **37.87 s** | **`+232.0%` (`3.32×`)** | **276.5 ms (`−71.7%`)** | **6.5 (`−93.4%`)** | **0.5 / `0`** | **104.5 / 244.5 ms** |

| Startup, Load & CPU Utilization (same 8 runs) | No plugin | Upstream default / `+G` | **Community `1227c` preview 1** | Change vs. no plugin |
| --- | ---: | ---: | ---: | --- |
| **Startup stage** (`Startup real time`, empty prefetch list) | 121.01 s | 155.22 s / 155.51 s | **30.01 s** | **`−75.2%` (`4.03×`)** |
| **Load cache recalc** (`RecalcCachedData`) | 2.616 s | 1.069 s / 1.070 s | **0.779 s** | **`3.36×` faster** |
| **Mean active logical CPUs** (during sim year) | 2.38 | 3.53 / 3.76 | **4.65** | **`1.95×` higher** |

The preview ran at **`2.04×`** the upstream default speed and **`1.75×`** preset G. Because `1227c` limits mid-tick rendering at fastest speed (`15 Hz`), its median frame gap (`25.7 ms`) was longer than upstream default (`18.6 ms`), and the two preview runs logged `2` and `11` gaps over `150 ms`. The busiest window thread still runs near **`98%`** of one logical core, leaving room for further main-thread work. Background DXGI submissions measure stall spikes, not foreground feel. Startup times vary heavily with disk and OS file cache state (one earlier preview startup logged `98.31 s`). [Full report in Chinese](LATE-GAME.zh-CN.md) · [trials](late-game-1227c/trials.csv) · [monthly](late-game-1227c/monthly.csv) · [days](late-game-1227c/days.csv) · [intervals](late-game-1227c/intervals.csv)

## Complementary Scenarios & Verification Highlights

| Scenario | Measured Result | Baseline & Platform |
| --- | --- | --- |
| **5,000-star late galaxy** (inherited Stage 3A–9 foundation) | Load **`483.4 s → 41.6 s` (`11.62×`)** · 1-year sim **`371.7 s → 111.7 s` (`3.33×`)** | vs. plugin-free vanilla `4.6.2` (`5800X3D + RTX 4080`, [UPSTREAM.md](UPSTREAM.md)) |
| **1,000-star fresh observer save** (1,080 days) | **`47.26 s → 38.95 s` (`+21.3%` over pure vanilla)** · `>100ms` slow days **`5.5 → 0`** · internal startup **`29.48 → 19.74 s`** | Early-game no-mod save vs. vanilla (`v1.2.0+G`: `48.35 s / −2.3%`, `i5-13490F`, [OBSERVER.zh-CN.md](OBSERVER.zh-CN.md)) |
| **58-mod startup & cold-cache prefetch** (controlled A/B) | Consecutive startup **`181.39 s → 97.00 s` (`−46.5%`)** · cold-cache 4-thread prefetch **`103.72 s → 76.22 s` (`−26.5%`)** | Alternating runs on 58-mod save; single-pass log newlines save ~`8 s` extra |
| **Month-edge `.01` & main-thread modules** (built into `1227c`) | `ModNode` CPU **`41.90 s → 16.03 s` (`−61.8%`)** · `571M` zero-value `lock xadd` skips (`99.990%`) · `.01` peak **`−23.8%`** (28W/0L) · `>150ms` excess **`−59.5%`** | Same-build A/B on 58-mod 2857 A.D. save (`i5-13490F`) |
| **Stellaris `4.6.2` load crash fix** (`fix_stale_modifier_refs`) | **26/26 loads `0` crashes** · 120-month (10-year) soak run **`0` crashes, `0` Windows error events** | Guards Paradox's `0x001DD898` stale-modifier write-back UAF bug |

*Zero-diff shadow verification highlights*: `215.2M` idle-fleet skips, `150M+` upstream checks, `7.2M` negative file-index checks, `4.23M` auto-survey / `temp_ship` cache checks (`99.972%` hit rate, `0` RNG drift), `2.84M` ship-design weight checks, and `1.43M` `ModNode` lazy/AVX2 checks—all with **`0` divergence**. Do not add percentages measured against different baselines.

For Steam Stellaris 4.6.2 (9281), Windows x64 with the system directory at `C:\Windows`, ordinary single-player saves only. The 4-way late-game benchmark used the actual public **1227c preview 1** ZIP; the earlier `38.95 s` fresh observer run used the local build (`5771eea`) with an identical PE `.text` code section SHA-256 and matching 64 INI values. The only physical CPU tested in-game for `1227c` was the `i5-13490F`; helper threads are selected automatically (`MTS_SMT_THREADS = 0`, Windows native scheduling).

Back up your save, exit the game and launcher, then open Steam → Manage → Browse local files. If another tool supplies `version.dll` or its origin is unclear, stop. Move any previous copy of this plugin, its INI and its file list outside the game folder. Extract only `version.dll` and `stellaris_mt.ini` from the preview ZIP next to `stellaris.exe`. Keep the bundled settings. After launch, check the fresh `stellaris_mt.log` for `is_stellaris=1` and `CONFIG: loaded 64 keys`. The base version still reads v1.2.0. To revert, exit, remove the two files and any newly generated `stellaris_mt_files.txt`, and restore the previous files.

## Optional tools

Compare two runs of the same late-game save. Measure simulation throughput and long presentation intervals separately. The offline tools have a Simplified Chinese interface and process your files locally.

**[Download Stall Check][stallzip]** · Extract the ZIP and open `Stellaris-Stall-Check.html` in a browser. No plugin is required. To compare simulation days, run the game with `-gamestatetimer` and keep the resulting `gametimer_*.tsv` from each run. For presentation intervals, supply two single-column files already trimmed to matching play windows. [Formats and examples][stall]

| Goal | Requirements | Download |
| --- | --- | --- |
| [Review stationary fleets with automation orders][fleet] | Local single-player save, read-only | [Fleet Check ZIP][fleetzip] |
| [Compare helper thread counts][multi] | Upstream v1.2.0 | [Multicore Lab ZIP][multizip] |
| [Compare launch and scheduling settings][boot] | Upstream v1.2.0 | [Boot & Simulation ZIP][bootzip] |
| [Choose one of six measured INI presets][presets] | Upstream v1.2.0 | [All presets ZIP][presetszip] |

Plugin configurations target Windows x64 and Stellaris 4.6.2 (9281). Back up your configuration before making changes. Download the [upstream plugin separately][plugin].

## Results across development stages

We timed 360 days of the same late-game save on an i5-13490F, from 2857.02.01 to 2858.02.01. The reference already had the upstream v1.2.0 plugin installed with our local configuration.

| Historical stage | Runs | Mean time | Throughput vs. reference |
| --- | ---: | ---: | ---: |
| Upstream v1.2.0, local settings | 3 | 73.65 s | Reference |
| December 25 combined build | 2 | 56.17 s | +31.1% |
| Fewer redundant render checks | 2 | 53.65 s | +37.3% |
| Distance sorting added | 2 | **51.17 s** | **+43.9%** |

The last stage used 30.5% less time. Distance sorting alone improved throughput by about 3.8% against its own control. The figures describe historical local builds. That historical series had no plugin-free control. The new [four-way benchmark](LATE-GAME.zh-CN.md) includes one. The community 1227c preview bundles these runtime, file-indexing, 4-thread warm-up, lookup and stale-modifier-ref load-crash fixes (while UI list clipping and bulk UI cleanup remain separate experiments); the standalone offline tools and upstream v1.2.0 INI presets do not include plugin code changes.

Separate tests measured startup through loading a save (181.39 → 97.00 s with indexing and lookup changes), four-thread prefetch after cache clearing (103.72 → 76.22 s, no benefit with warm caches), and UI clipping (2.425 → 0.637 ms per 1,000 items). One candidate completed five loads and two 120-month runs. Each test used a different baseline. Do not combine the gains.

[Methods and limitations in Chinese](RESULTS.zh-CN.md) · [62 historical runs, CSV](benchmarks-462.csv) · [Public INI comparisons][presets]

## Separate experiment · Bulk UI cleanup

The same experimental build ran four times in OFF, ON, ON, OFF order. Each run encountered one batch of 1,174 removals. A temporary index and a bounded search from the live tail avoided repeated scans from the head. A separate verification run checked the survivor order and links after every removal and found no differences.

| Mean of two runs per setting | Off | On |
| --- | ---: | ---: |
| Time spent removing the batch | 180.19 ms | 3.99 ms |
| Longest presentation interval near the target month boundary | 282.52 ms | 100.50 ms |
| Elapsed time for 28 game months | 85.33 s | 90.92 s |

Cleanup time fell by 97.8%. Mean elapsed time increased by 6.5%. The first pair took 14.64 s longer with the option enabled, while the reverse pair took 3.47 s less. Background load and presentation counts varied. These measurements cannot establish a game-wide speedup. Both conditions used the experimental plugin.

Tested on a Core i5-13490F, 32 GB RAM, RTX 3060, Windows 11 Pro x64 and Stellaris 4.6.2 (9281), using one late-game save with 58 mods and no DLC enabled. Other CPUs, saves and multiplayer have not been verified for this change.

**[Developer documentation][ui] · [C++17 source and tests][uizip] · [Measurements CSV][data]**

The opt-in component requires host integration. The experimental bulk UI cleanup is separate from the community 1227c download. The player tools above work independently of this experiment.

## Attribution and branches

This is a community fork of [tom63001 / TrueMultiThreadingStellaris][up]. The [community-1227c](https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/tree/community-1227c) branch contains the Windows plugin source and tests, and the [community branch][community] contains the offline tools and tests. See also [earlier research][research]. The default branch retains the upstream v1.1.0 code and its original [English](UPSTREAM.md) and [Chinese](UPSTREAM.zh-CN.md) documentation. The upstream benchmarks use a separate baseline.

[MIT license](LICENSE) · [Third-party notices](THIRD_PARTY_NOTICES.md) · Unofficial community project, unaffiliated with Paradox Interactive.

[community]: https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/tree/community-tools-462/community
[stall]: https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/tree/community-tools-462/community/stall-check
[stallzip]: https://raw.githubusercontent.com/lunxingming-wq/TrueMultiThreadingStellaris/community-tools-462/community/stall-check/Stellaris-Stall-Check.zip
[ui]: https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/tree/community-tools-462/community/ui-cleanup
[uizip]: https://raw.githubusercontent.com/lunxingming-wq/TrueMultiThreadingStellaris/community-tools-462/community/ui-cleanup/Stellaris-UI-Cleanup-Source.zip
[data]: https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/blob/community-tools-462/community/ui-cleanup/measurements.csv
[multi]: https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/tree/community-tools-462/community/multicore-462
[multizip]: https://raw.githubusercontent.com/lunxingming-wq/TrueMultiThreadingStellaris/community-tools-462/community/multicore-462/Stellaris-Multicore-462.zip
[fleet]: https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/tree/community-tools-462/community/fleet-462
[fleetzip]: https://raw.githubusercontent.com/lunxingming-wq/TrueMultiThreadingStellaris/community-tools-462/community/fleet-462/Stellaris-Fleet-462.zip
[boot]: https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/tree/community-tools-462/community/boot-sim-462
[bootzip]: https://raw.githubusercontent.com/lunxingming-wq/TrueMultiThreadingStellaris/community-tools-462/community/boot-sim-462/Stellaris-Boot-Sim-462.zip
[presets]: https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/tree/community-tools-462/community/presets-120-13490f
[presetszip]: https://raw.githubusercontent.com/lunxingming-wq/TrueMultiThreadingStellaris/community-tools-462/community/presets-120-13490f/downloads/TMTS-1.2.0-all.zip
[up]: https://github.com/tom63001/TrueMultiThreadingStellaris
[plugin]: https://github.com/tom63001/TrueMultiThreadingStellaris/releases/tag/v1.2.0
[research]: https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/blob/research-462/RESEARCH.md
