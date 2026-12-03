# `RQ1-R3` — facts per version

**One line:** on this tree each graph version stores **2** facts at the median (the store's own
dump, per-version counts), the busiest version storing **4**; the same run's probe keeps
**10 006** versions alive with an 18.3 MB graph-space peak.

Base: `cf6b60e2eeaa` (`readings/rq3-l3-rq1-r3`, tip after the RQ2-2 and Tiles work). If the tip
moves, only the rows whose input moved need re-reading; the counting class does not depend on
timing.

## How the number was taken

- **Vehicle: the fact store's dump.** `camel inspect --facts <file>` prints one `FACT {...}` line
  per stored fact, and every line carries `stamp.revisions: [{graph, revision}]` — the version each
  fact was computed for. A version is `(graph, revision)`; its fact count is the number of lines
  naming it. The counts below are those line counts, so nothing is estimated from memory or from a
  working set.
- **What the store's own counters say, and why they are not the reading.** Both fact stores declare
  `counts()` as an **operation** counter, not an entry count per version:
  `src/kernel/runtime/facts.h:265` `struct Counts { size_t puts, hits, misses, stale, revalidated,
  computed; }` and `src/kernel/facts/include/camel/facts/facts.h:446` the same shape. Neither has a
  per-version entry count, and neither has a byte count — which is why the spec's original metric
  ("bytes ... from the fact store's own counter") has no source, and why this row reads counts from
  the dump instead. `FactStore::size()` is one total, and `forEach` walks what is stored; the dump is
  that walk printed.
- **Programme: the R2 probe**, `benchmarks/cc/probes/v1_version_live.cml`, 10^4 rounds of
  `with_grad` under `opt::cse`, as its header names. Its own `[camel] spaces:` line is read in the
  same run, at the default graph-space budget and at `--spaces graph_mb=64`.

## The counts

`camel inspect --facts benchmarks/cc/probes/v1_version_live.cml`, Release install, exit 0:

| | value |
|---|---|
| `FACT` lines | **14** |
| versions carrying facts | **7** (6 stamped versions + the graph-content group, see below) |
| **median facts per version** | **2** |
| **max facts per version** | **4** |
| min / p90 | 1 / 4 |
| kinds | `core.effects` 6, `core.resources` 4, `core.arrangeable` 2, `core.controlRegions` 1, `std.execPlan` 1 |
| class | all `derived` |

Per version:

| version | facts |
|---|---|
| `main` rev `9603718858569295485` | 3 |
| `__root__` rev `13299806361149459858` | 2 |
| `prelude::reduce<float>` rev `559594196896406682` | 2 |
| `h` rev `8118468507950718661` | 1 |
| `prelude::to_array` rev `16908432853508091897` | 1 |
| `step` rev `14958140049694959890` | 1 |
| no stamp (graph-content facts) | 4 |

The four lines with no stamp are the graph-content class: their value *is* the graph, so they are
printed without a version stamp and cannot be attributed to one version. Excluding them, the ten
stamped facts sit on six versions — 3, 2, 2, 1, 1, 1 — median **1.5**, max **3**; with the
graph-content group counted as its own row the median is **2** and the max **4**. Both readings are
stated because the first is "per version" in the strict sense and the second is what the dump's rows
give.

## The same run's probe

`v1 rounds=10000 total=57500.000000`, exit 0, both budgets:

| field | default budget | `--spaces graph_mb=64` |
|---|---|---|
| `graph_versions_live_max` | 10 006 | 10 006 |
| `graph_versions_live_final` | 10 006 | 10 006 |
| `graph_versions_max` / `_final` | 0 / 0 | 0 / 0 |
| `graph_programs_max` / `_final` | 0 / 0 | 0 / 0 |
| `graph_peak_kb` | 18 757 | 18 757 |
| `graph_used_kb` | 0 | 0 |
| `graph_allocs` | 40 013 | 40 013 |
| `graph_collections` | 1 | 1 |
| `graph_limit_mb` | 256 | **64** |
| `graph_sweep_ms` | 0.000321 | 0.000491 |

The 64 MB budget changes only the limit: the peak (18.3 MB) stays under it, so the two runs agree
field for field and the small budget is not a second reading, it is the check that the default's
headroom is not doing work. `graph_versions_max=0` beside `graph_versions_live_max=10006` is printed
verbatim: the max counter of built versions was never raised on this path, while the live counter
records 10 006 — one more than the 10 000 rounds, which is what the probe's own header says to read
(what stays live, not what was built).

## Command, run, provenance

```
internal/tools/camel-remote.ps1 -Path <tree> -NoBuild -Build release \
  -Plan benchmarks/cc/paper-data/rq1-r3-fact-counts.plan.toml -Tier all -Jobs 2 -NoGpuWatch \
  -FetchFile 'pass/rq1-r3-fact-counts/all/stdout.txt' -FromThisRun
```

- run `20261204_043736_51380_ege1`, case `[PASS] all` 11.37 s, `[SUMMARY] total: 1, pass: 1, fail: 0`, `RUN_EXIT=0`
- `[INFO] camel executable (release)`, `[provenance] tip cf6b60e2eeaa | binary built 2026-12-04T04:11:36+08:00 | camel sha256 5346a7a5e7db`
- host load 60.12 → 56.43 (1m), `[TREE] clean`
- driver `benchmarks/cc/paper-data/rq1-r3-fact-counts.py` + `.plan.toml`; raw output kept outside the
  tree at `D:\Temp\rq1-r3-batch\rq1-r3-counts.txt` (`7AD99D1D…`, 1938 B)

## Limits

> **口径（`D-1204-93`(2)）**：这是**编译后版本**的事实数（`--facts` 属 `inspect`，**只编译、不运行**）；
> **本树没有运行期按版本的事实数打印路径，定版前不加**。严格口径（去掉 4 条无 stamp）median **1.5** / max
> **3** 也列出，论文引 median **2** / max **4**（全部 14 条 `FACT` 按 7 个版本分组，含无 stamp 那组）。

- The load was 46–60 all night; nothing here is a timing reading, so the load enters only the record.
  The probe's `graph_sweep_ms` is quoted as the line prints it, not as a measurement of overhead.
- "Version" means `(graph, revision)` as the stamp names it. A graph-content fact has no stamp; it is
  counted in its own row and excluded from the strict per-version figures.
- **These are the versions the compiled programme has, not one row per one of the probe's 10 000
  run-time versions.** `--facts` is the `inspect` command: it compiles the programme and dumps what
  the store holds, it does not run it, so a fact that would only be stored while the 10^4 rounds
  execute is not in the dump. No path in this tree prints the run-time store per version (the exit
  reports are `[camel] spaces:` and `[camel] blocks:`, and `counts()` is operations), so a dump of
  the *running* programme would need one new line of code — reported here rather than worked around.
- `origin/integration` does **not** carry `a2611d8d5c` (nor the merge `d9f438f210`) at the time of
  this reading; the same content reached it as `fc8fbc1ba0`, and `af74abda3b` (in-place write of
  nested array elements) is on it.