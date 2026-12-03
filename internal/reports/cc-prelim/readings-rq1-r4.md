# `RQ1-R4` — the first execution of a new version

**One line:** on this tree a new version's first execution costs **0.104 ms** at the median
(graph built, compiled, run), a fresh process's first round **0.186 ms**, the same call with the
graph already built **0.0212 ms**, and the execution after it **0.000641 ms** — so the first
execution is about **162×** a later one.

Base: `569e3f17ed78` is the commit that carries this page's programme and driver
(`benchmarks/cc/paper-data/first-execution.cml`, `rq1-r4-first-execution.py`), on
`docsgen/r3-fact-counts`; the `RQ1-R3` reading was taken on an **earlier commit of that branch**,
`cf6b60e2eeaa` — same branch, different tip, and no number on either page comes from the other's
run. Install: Release, `--version` reports
`…_g438f5ab6a6`. If the tip moves, this is a §"per version" quantity and does not depend on rows
elsewhere; re-read only if the bytecode compiler or the graph builder changes.

## What was measured, and where the boundary is

One programme, `benchmarks/cc/paper-data/first-execution.cml`, twenty rounds per process, twelve
fresh processes. Each round makes new versions of the gradient of `h` and times **three regions
apart**, each one a single `time::timed` call (whole nanoseconds), so no number below is a
subtraction:

| number | what the timed region covers | where the boundary is |
|---|---|---|
| `cold_ns` | `with_grad(h)` **and this version's first call**, in one region | starts at the line building the graph, ends when the first call returns: 建图 + 编译 + 第一次跑 |
| `first_ns` | the first call of a version **whose graph was built outside the timers** | starts at the call, so the graph is in but its bytecode is not: 编译 + 第一次跑 |
| `warm_ns` | that same version's **second call** | the version and its bytecode are already there: 图已在 |

`cold_ns` and `first_ns` are different versions of the same function (one timed from the build, one
timed from the call), which is what separates "首执行" from "编译 + 第一次跑". Neither includes
process start-up or module compile: `main` is entered before any timer is open, and the programme
opens none there.

## The numbers (Release, `time::timed`, ns)

| reading | n | median | 95% bootstrap CI | min | max |
|---|---|---|---|---|---|
| **cold, first round of a fresh process** | 12 | **186 036** (0.1860 ms) | [175 922, 213 233] | 147 262 | 349 659 |
| **cold, every round** | 240 | **103 919** (0.1039 ms) | [102 857, 105 191] | 93 328 | 349 659 |
| **first call, graph built outside the timers** | 240 | **21 201** (0.0212 ms) | [21 036, 21 336] | 19 708 | 120 110 |
| **second call (图已在)** | 240 | **641** (0.000641 ms) | [627, 651] | 541 | 1 954 |
| cold, per-run median then median | 12 | 103 841 | [101 770, 105 577] | 99 691 | 108 838 |
| first, per-run median then median | 12 | 21 130 | [20 963, 21 298] | 20 855 | 22 297 |
| warm, per-run median then median | 12 | 638.5 | [627, 647] | 611 | 671 |

The interval is a 95% percentile bootstrap over the samples (10 000 resamples, seed 1204), the same
construction the `readings-1204` batch used.

Both partitions of the cold side are reported because the ask names both: "新进程首轮" is the
12-sample row, and each of the 240 rounds is itself the first execution of a *new* version (one new
version per round, as the probe beside it counts: `graph_versions_live_max=10006` over 10 000
rounds). The fresh-process row is the larger of the two — 0.186 against 0.104 ms — which is the
process's first touch of the graph builder and the bytecode compiler, not a per-version cost.

Ratios, from the medians: first execution ÷ later execution = 103 919 / 641 ≈ **162×**; a fresh
process's first round ÷ later execution ≈ **290×**; 编译 + 第一次跑 alone ÷ later execution ≈ **33×**.
The cold side carries about 0.083 ms that is neither compile nor execution — the graph build — which
is 4× the compile-and-run part.

## How this differs from the `first_execution` number already on the table

The `R7` page carries `first_execution` at **0.688 ms on the workstation and 0.770 ms on the host**
(`readings-1204/r7/README.cn.md:28`, tip `3c95c41494`), each with 2 phases and summed for one run.
That is **not** this quantity, and the two must not be combined or divided. `R7` also records an
**older** figure, **0.738 ms**, which belongs to the old tip `169b04d46d`, host, quiet window
(`readings-1204/r7/first-segment-restatement.cn.md:27`); it is kept here as history and is **not a
current reading** — the current tip is the 0.688 / 0.770 pair above.

| | `R7` at `3c95c41494` | this reading |
|---|---|---|
| build | **profile** / RelWithDebInfo, `std::profile` phases | **Release**, no profile code |
| value | workstation **0.688 ms**, host **0.770 ms** (2 phases, summed for the run) | **0.1039 ms** per version (`cold`, build + compile + first call) |
| timer | the profile report's `exec:plan` and `fvm:bytecode` spans | `time::timed` around the call |
| denominator | **one run** of the training-residual-chain programme (median over 7 rounds) | **one new version** (median over 240 samples) |
| programme | `training-residual-chain.cml`, a training chain | the gradient of `x*x + 3x`, one call |
| machine | workstation `i7-14700K` / host `88zjwei`, each its own set | the build host, Release install `_g438f5ab6a6` |
| what it answers | what share of a run goes into making and compiling versions | what one version's first execution costs |

A per-run total over many versions cannot be divided into "per version" — the spec's `Not:` line for
this cell says exactly that ("a total over 12 000 versions"), and the two builds differ anyway. Both
`R7` figures are share-of-a-run readings on a profile build; this page's 0.1039 ms is a per-version
cost on a Release build. The page says which machine each number came from because `R7` has two.

**Why `R7` is the one set on a profile build:** that build exists there for the **phase decomposition
and the `live-version-holders` count** (the counter is compiled in only when `kProfile` is true), **not
for time** — a profile build carries instrumentation a Release build does not. So its times are never
divided by, or tabulated against, a Release reading: this page compares the two **definitions** side by
side and quotes no quotient across them, and `R7`'s own shares stay inside `R7`'s seven-round set.

## Command, run, provenance

```
internal/tools/camel-remote.ps1 -Path <tree> -NoBuild -Build release \
  -Plan benchmarks/cc/paper-data/rq1-r4-first-execution.plan.toml -Tier all -Jobs 2 -NoGpuWatch \
  -FetchFile 'pass/rq1-r4-first-execution/all/stdout.txt' -FromThisRun
```

- run `20261204_045448_26600_4sal`, case `[PASS] all` 3.06 s, `[SUMMARY] total: 1, pass: 1, fail: 0`, `RUN_EXIT=0`
- `[INFO] camel executable (release)`; `[provenance] tip 569e3f17ed78 | binary built 2026-12-04T04:11:36+08:00 | camel sha256 5346a7a5e7db`
- `camel --version` as the driver read it: `Camel v0.2.50 (Build c67a9659d481_archive/bare_integration_20261128_7624_g438f5ab6a6)` — the `_g` suffix names the commit the binary was built from, `438f5ab6a6`
- **install revision** `_g438f5ab6a6` (Release, build host, `[TREE] clean`); **tip at read time** `569e3f17ed78`
  — the two are different on purpose: the binary was built from `438f5ab6a6`, the run read a tree whose tip was
  `569e3f17ed78`. Quoting "built from" and "read on" as the same sha would be wrong.
- host load 54.52 → 52.47 (1m), `[TREE] clean`; 12/12 processes exited 0
- driver `benchmarks/cc/paper-data/rq1-r4-first-execution.py` + `.plan.toml`; programme
  `benchmarks/cc/paper-data/first-execution.cml`; raw output kept outside the tree at
  `D:\Temp\rq1-r4-batch\rq1-r4-first-execution.txt` (`F1C6F1AF…`, 4003 B)

## Limits

- **The host was loaded (1 m load 52–57) while this was taken.** The numbers are what the
  programme's own regions report; they are not comparable with quiet-host readings, and the µs-scale
  outliers (349 659 ns cold in one first round, 120 110 ns in one `first_ns`) are the host, not the
  compiler. The intervals above are the size of that noise, quoted as such.
- Nothing here is a timing *window* reading: no affinity mask, no priority change, one run at a time
  by construction (the plan runs one case).
- The three numbers are per call, not per round: a round builds two versions, one to time the build
  with the call and one to time the two calls, so a round's wall time is not their sum.
- A Release build prints no `exec:plan` / `fvm:bytecode` spans, so this page cannot split the 0.0212
  ms into plan and bytecode; that split exists only in a profile build and is what `R7` reports.

## Citation notes (口径)

The fragments below are copied from the freeze record before it was narrowed: that page now records only the freeze itself, and the notes that keep a number from being misquoted live with the reading they belong to. Read them before citing this page.

- 「它与 R7 的 `first_execution`（0.688/0.770 ms）**不是一个量**：不同构建、不同计时器、不同分母，不得相除或相加」（来自定版页收窄前 §2.4）
- 「`first_execution 0.738 ms`」＋「旧尖宿主 profile 读数（13 相 `commit` 28.893 ms 那条）；本晚同机同窗工作站是 0.688、宿主 0.770」（来自定版页收窄前 §4，同一行的两栏：不得引 / 为什么）

（以上各条都是定版页收窄前的原文片段，照搬未改写；不改写、不新增判断。）
