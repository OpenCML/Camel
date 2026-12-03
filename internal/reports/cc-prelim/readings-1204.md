# Readings handed back on 2026-12-04 (overnight, before the 12:00 freeze)

One page for the paper writers: what was read, where the files are, and which
sha256 they were reported with. The files live outside the tree (in `D:\Temp`);
they are not committed, by the readings rule that says a reading is handed back,
not committed. A number here is the number the lane reported; each lane's own
meta carries the command text, the install revision and the load record.

## How every reading on this page was taken

- The build host judged correctness only. Timing was taken on the workstation:
  affinity mask `0x0FFF5555`, `-t 20`, process priority `High`, one reader at a
  time, the window opened by the coordinator.
- `time::timed` measures the work, not the process wall time, unless a row says
  otherwise in its own meta.
- An install is named by its `revision`; `camel.exe` and `libs/libcamel.dll`
  digests are in the metas. The release used for most of tonight is
  `9e62d629ed…` (Release, `dirty=false`, `camel.exe`
  `6e38f00d…`, `libcamel.dll` `28fe5eed…`).
- The machine is `KOGLER-WORKSTATION` (28 logical cores). Earlier metas of this
  batch, and the pre-protocol matrix meta, write `KOGLER-WORKSTAT`: the same
  machine with the name truncated. The `RQ1-M7` meta and its generator were
  corrected; the two CSVs were not touched, which is what shows only the name
  changed.
- A timing reading is never taken from a build made on the build host: that host
  is Linux and its `out/latest/bin/camel` is an ELF binary, which a Windows
  workstation cannot run. Build and measurement therefore stay on the same
  machine for anything that contains a wall clock.

## The readings

| Reading | Status | Files (outside the tree) | Environment |
|---|---|---|---|
| `RQ1-M1/M2/M3` peers | **done: A1 plus the twelve AWFY and four CLBG cells** | `D:\Temp\peers-batch-final3\perf-peers.csv` `97F526EE…`, `perf-peers.meta-notes.json` `8553895C…`, `peer-file-hashes.json` `15AE6DC5…` | CPython 3.12.1, Node v24.21.0, clang 22.1.0-rc3; AWFY pinned `23a67e76…`, mirror `13565281…`. A1 re-read in the same window: CPython `307.6225` / Node `20.9379` / clang `5.3106` ms, ratios to Camel `×15.507 / ×227.831 / ×898.262`; the four-batch spread of CPython in one window (`279.62 / 288.84 / 303.74 / 297.96 / 307.62`) is quoted as the size of the noise, not as precision. AWFY cells (cpython/node/clang, ms): a3 `0.6061/0.0331/0.0069`, a4 `9.5589/0.3255/0.2019`, b1 `396.4886/15.9942/16.4146`, b4 `1.0616/0.0738/0.0102`; CLBG: b2 py `5.8863`, b2 clang `0.06`, b3 node `1.237`, b3 clang `0.7712`. Three cells stay `not_measured` with reasons in the meta (`a2 py`: the mirror is `multiprocessing`-spawn and Windows cannot restart the peer module; `a2 C++`: `apr_pools.h` absent; `b3 py`: the official body is `Pool(processes=4)`); `b2`'s Camel column and ratio stay `not_measured` because the unit is a step, not a whole run — the CSV leaves them empty instead of writing 0 |
| `RQ1-M4/M5` `prl`/`jit` columns | **done (windows 2, 36 + 18 cells)** | `D:\Temp\m45\out\m4\perf-prl.csv` `2608DB39…`, `perf-prl.meta.json` `EE3D8FEC…`, `D:\Temp\m45\out\m5\perf-jit-opt.csv` `030B1583…`, `perf-jit-opt.meta.json` `E9DB1857…` | built from `05e5a36a90` in a detached tree (`D:\Temp\m45-tip`), `BUILD_SECONDS=229`, `dirty=false`, `rounds_read=4`, `k=3`; window 1 was lost to a build that never started, which is recorded rather than glossed. M4 `prl` over `nvm`: b1 `6.60×`, b3 `6.19×`, a4 `3.90×`, a2 `3.43×`, c0 `3.25×`, b2 `1.96×`, c1 `1.79×`, but a3 `0.30×` and b4 `0.77×` (a3 is 1646 ms against 496 ms — a reversal, four rounds, not noise). M5 `std::opt` on `std::jit`: `0.99–1.86×` (b3 `1.86×`, c1 `1.34×`, a2 `1.19×`; a3 and b2 no gain). `a4/prl-opt` is bimodal (`min 336.9`, `max 1720.5`, median 1699.4 ms) and is marked "to be re-read" rather than stable |
| `RQ1-M6` start-up row | peer columns **done**; `std::cpp` two cells running | `D:\Temp\m6-peers\startup-peers.csv` `C18A6872…`, `startup-peers.meta.json` `8B418DCC…`; instrument `D:\Temp\rq1m6\collect-startup.mjs`, `D:\Temp\rq1m6\run-window.ps1` | start-up = process wall minus the program's own main body, measured on a copy with two inserted lines, the originals untouched. Twelve cells (median / n=9 / 95% bootstrap CI, ms): python a3 `29.24` a4 `31.30` b1 `28.69` b4 `29.37`; node a3 `77.86` a4 `73.78` b1 `71.47` b4 `70.90`; cpp a3 `9.18` a4 `8.77` b1 `8.20` b4 `9.32`; medians of medians python `29.30` / node `72.63` / cpp `8.98`. Against Camel's twelve-program startup medians **in the same window** (nvm `44.03` / fvm `44.32` / jit `47.17` / prl `48.15` ms, the `ok` summary rows of `startup-peers.csv`) the row is same-order: a3 CPython `×0.66`, Node `×1.77`, cpp `×0.21`. The four older values (`26.05 / 25.90 / 26.10 / 31.90`) sit in the same file as **`superseded`** rows — a different reading in a different window — and are **not** current readings, so the ratios that used them (`×1.13 / ×3.0 / ×0.35`) are superseded with them; Camel's `cpp` number is **not** comparable to the peers' `cpp` column (it is translate + compile + run, three parts). 24 cells `not_measured` with per-cell reasons in the meta (18: the manifest pairs no reference implementation with the row; 4: the checkout has no CLBG web-page file; 2: no node implementation) |
| `R7` runtime share | done | `D:\Temp\rq1-r7\runtime-share.csv` `4B0CDEAC…`, `.meta.json` `FB19315D…` | profile install `revision 1865808a18`, `config=RelWithDebInfo`, `camel.exe` `53F86956…`, `libcamel.dll` `7B66C9BB…`: whole process `852.299` ms; version management `12.199`, `std::macro` stage `11.873`, sum `24.072` ms, share **`2.864%`** (CI 2.741–3.048) — where `2.864%` is the **median of the per-round ratios** `(collection + macro) / whole_ns` over the 9 rounds kept (10 runs, round 1 dropped), **not** the ratio of the medians: `24.072 / 852.299 = 2.824%` is that other construction and is not this number. Stated as a **lower bound** because `commit` and "first execution of a new version" have no timing line in this build and are written `not-measured`; `std::opt` / `std::fvm` / `gct` are listed but not added, their spans overlap. `R7` is now measured as the union `D-1204-90`(4) asks for, on both machines — `readings-1204/r7/README.cn.md` (tip `3c95c41494`: workstation `6.386%` / host `5.447%`) — whose classes `①②③` are ratios of medians while `④` and this old-tip share are medians of per-round ratios |
| fault shapes `826` | done | `D:\Temp\fault-826\fault-shapes-by-stage-b3.csv` `F4DF7FD7…`, `fault-b3.meta.json` `A9952971…` | thirteen shapes at both totals (`--total 40` and `--total 60`), read in seven seconds on `acc7e4c376`; the table is cell-for-cell the same as batch 2 — no shape changed behaviour at the tip, and shape 13 is still `absent_unseen` (the apparatus cannot reach it rather than it being missed) |
| `RQ1-M7` sizes, setup facts, per-cell intervals | done (facts + transcription) | `D:\Temp\rq1m7\perf-sizes.csv` `66daf578…`, `perf-matrix-ci.csv` `04a1e19a…`, `perf-matrix.meta.json` `c53a3bf8…` | instrument `benchmarks/rq1/matrix/facts.mjs` at `2a41f8c58c` |
| `RQ1-M8` graph-derived parallelism bound | done | `D:\Temp\rq1m8\m8\perf-bounds.csv` `2d68f186…`, `rq1-m8-bounds.csv` `1304cc71…`, meta `037663d8…` | `c1` 1.6667, `c2` 2.5385, `c4` 2.0 |
| `RQ1-M12` B1 size sweep | done | `D:\Temp\rq1-m12-b1.csv` (120 rows, 11 columns) | 119 ok / 1 timeout (60 s cost gate) |
| `RQ1-M13` class D against PyTorch/NumPy | done | `D:\Temp\rq1-m13\m13-classd.csv`, `.meta.json` | torch 2.4.1+cpu via `py -3.11`, same mask |
| `RQ1-R1` commit at 10^6 | queued | — | — |
| `RQ1-R2` version lifetime | done earlier (contaminated rows labelled) | — | see the backlog row |
| `RQ1-R3` facts per version | **done: page `readings-rq1-r3.md`** | raw output kept outside the tree | `camel inspect --facts benchmarks/cc/probes/v1_version_live.cml`: 14 `FACT` lines on 7 versions, **median 2 / max 4** facts per version (strict per-version, excluding the 4 no-stamp graph-content facts: `3,2,2,1,1,1` → median 1.5 / max 3); the same run's probe keeps 10 006 versions alive at an 18.3 MB graph-space peak |
| `RQ2-1` cumulative ablation | done | `D:\Temp\rq2-parts-6fbf\rq2-parts.csv`, `.meta.json`, `rq2-parts-rounds.csv` | program `6fbf143b10` on base `a10c135273`, driver `616c6261e2` |
| `RQ2-2` `onnx::run` against the direct call | **done: page `readings-rq2-2.md`** | `D:\Temp\rq2-2-batch\onnx-run-vs-direct.csv`, `meta.json` (raw output outside the tree) | `benchmarks/rq2/c3_onnx_vs_direct.cml` on `std::fvm`, run `20261204_040639_4968_bwny`, 7/7 reps kept, host load 1 m 23.55 → 24.30: 7/7 `max_abs=0.0`, `logits_sum=-192.71596`; direct `0.1119` ms, `build 71.21` / `onnx_first 69.13` / `onnx_warm 24.98` ms; **`ratio_first 718×`** (range 154–1524). **`718×` is the median of the per-round ratios; the ratio of the medians is `618×` — the two are not interchangeable**, and `ratio_warm` is not quoted as a point value |
| `RQ2-3` agreement | **done: re-taken, page `readings-1204/rq2-3.cn.md`** | tree `550498a39c`, `readings-1204/rq2-3-consistency.csv` (+ `.meta.json`), raw table and logs outside the tree at `/tmp/rq23-5504` on `tangshan88` | 93 cells under the paper's names (four configurations × 23 + `C2`'s ONNX cell); driver in the tree (`benchmarks/cc/paper-data/rq2-3-consistency.py`). **87 `yes` / 5 `no` / 1 `not_measured`**: `C0`, `C1`, `Rjit` bitwise equal to the reference; the five disagreements are all `C2` (`tiles::compile` on the `#gpu` variant), measured max abs `9.5367431640625e-07` (`logits.npy`, two ulp), max rel `8.286606316687539e-05`; the largest *printed* difference is `logits_sum`'s `4.0000000012696546e-05`, which is the print's precision; `C2`'s ONNX cell is empty because the export is **correctly refused** once `tiles::compile` has put a block on the device (`ExportUnsupported: impure operator 'tiles:download_block'`; the older install exported only because tiles placed nothing there -- a silent fallback, not a laxer exporter). The earlier `616c6261e2` table (93/93 equal) is kept on the page, labelled stale |
| `RQ3-L2` general batching corpus | done | `D:\Temp\rq3l2\n2.csv` `e8ada75a…`, `n2.meta.json` `d07fb3f6…`, `n2.recheck.txt` `00e6270d…` | corpus `readings/n2-corpus@cccb3d9e57` |
| `RQ3-L4` quantization through `--arg` | done, three routes | `D:\Temp\rq3l4\n1-quant.csv` `522f4b58…`, `.meta.json` `3ad49167…` | branch `readings/rq3-quant@59db9c17c0` |
| `RQ3-L8` library sizes | done, paper rows | `D:\Temp\rq3-l8-paper\count-library-lines-paper.csv` `02490ebc…`, meta `b4c3d4f7…` | script `01a7cf321f` (`--paper-rows`) |
| `SUP-1` macro reads a configuration file | done | `D:\Temp\sup1-batch\macro-reads-config.txt` `0c11de6c…`, meta `72786e46…` | all five criteria met |

## The three numbers that went sideways tonight, kept visible

1. **`RQ1-M1` A1 spread is about 8%**, not 3%: four batches in one window read
   CPython `279.62 / 288.84 / 303.74 / 297.96` ms. The formal number is the clean
   batch (`297.96`), and the other three stay as the size of the spread. Two of
   the four ran while `M13` had a `camel` process going; those are labelled
   contaminated and are not the formal reading.
2. **`RQ1-M1/M2/M3`'s other twelve cells cannot be measured at the pinned AWFY
   commit as-is.** That generation is an SOM port: no `run()`, no size argument
   (`n=9` written into the object), and the C++ side is `benchmark.h` with
   snake_case names and no `harness.h`. CLBG's code exists only as web pages at
   that pin (the raw endpoint answers with a proof-of-work page). Per the
   decision-maker the twelve cells are re-read after scaling copies of the peers
   (size constants only, diff into the meta) and by way of the public mirror
   `greensoftwarelab/Energy-Languages` with its own pinned commit.
3. **`RQ2-1`'s claim numbers and tonight's numbers differ by 4–100×.** Claim:
   scalar 1.9 ms, tensor 137 ms, whole run 143 ms. Measured on the program whose
   gradient is built once outside the loop: scalar `0.0193` ms, tensor `32.89`
   ms, total `47.65` ms. The likeliest reason is that the claim's numbers come
   from the older program (`with_grad` inside the loop, `now()` wall clocks) —
   exactly the two things the spec's Path line says to fix. Nothing was fitted
   to the claim; both sets are reported side by side.

4. **The matrix's `c3` row changed its size after the first smoke reading, by the
   owner's rule.** The row was `n=200 epochs=20` (its expected value `11221`); the
   owner's rule is that a cell under 5 ms must be made larger, and at that size
   the compiled row was `0.3–0.4` ms. The row is therefore `n=2000 epochs=100`,
   whose `kfold` arithmetic is `7463`; the expected value is recomputed at that
   size and the 12:00 matrix becomes about 100× slower on this row (`c3/nvm`
   about 5.6 s a round, ten rounds about 56 s a cell). The 3 December batch was
   already at the larger size, so those three lines are the reference, not an
   error.
5. **One window overlapped another and the overlap is recorded, not hidden.**
   The `M6` compiled cells started at 01:56:14 while the `M4/M5` driver was still
   writing (`perf-jit-opt.csv` at 01:58:16), so rounds inside that interval are
   marked incomparable and only those rounds are re-read; the machine is a
   single-reader line and the coordinator opens the windows one at a time.

| Row | Lang files / lines | C++ files / lines |
|---|---|---|
| 求导 differentiation | 4 / 998 | 8 / 4578 |
| 批处理 batching | 3 / 302 | 56 / 22540 |
| 量化 quantization | 1 / 7 | 0 / 0 |
| 优化器 optimizer | 1 / 341 | 27 / 6371 |
| ONNX 导出 ONNX export | 1 / 17 | 19 / 10632 |

Whole-tree note (not a row): 57 files / 5638 Lang lines / 629 files / 144113 C++
lines, 48 libraries. One counter for both languages: non-blank lines after
comments and string contents are removed.