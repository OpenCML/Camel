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

## The readings

| Reading | Status | Files (outside the tree) | Environment |
|---|---|---|---|
| `RQ1-M1/M2/M3` peers | **A1 only** | `D:\Temp\peers-batch-final2\perf-peers.csv` `4e46d3f0…`, `perf-peers.meta-notes.json` `bbf5e139…` | CPython 3.12.1, Node v24.21.0, clang 22.1.0-rc3; AWFY pinned `23a67e76…` |
| `RQ1-M4/M5` `prl`/`jit` columns | running in window 1 | `D:\Temp\m45\perf-prl.csv`, `perf-jit-opt.csv` | built from the tip that holds `macro` (`1865808a18`) |
| `RQ1-M6` start-up row | not taken | — | — |
| `RQ1-M7` sizes, setup facts, per-cell intervals | done (facts + transcription) | `D:\Temp\rq1m7\perf-sizes.csv` `66daf578…`, `perf-matrix-ci.csv` `04a1e19a…`, `perf-matrix.meta.json` `c53a3bf8…` | instrument `benchmarks/rq1/matrix/facts.mjs` at `2a41f8c58c` |
| `RQ1-M8` graph-derived parallelism bound | done | `D:\Temp\rq1m8\m8\perf-bounds.csv` `2d68f186…`, `rq1-m8-bounds.csv` `1304cc71…`, meta `037663d8…` | `c1` 1.6667, `c2` 2.5385, `c4` 2.0 |
| `RQ1-M12` B1 size sweep | done | `D:\Temp\rq1-m12-b1.csv` (120 rows, 11 columns) | 119 ok / 1 timeout (60 s cost gate) |
| `RQ1-M13` class D against PyTorch/NumPy | done | `D:\Temp\rq1-m13\m13-classd.csv`, `.meta.json` | torch 2.4.1+cpu via `py -3.11`, same mask |
| `RQ1-R1` commit at 10^6 | queued | — | — |
| `RQ1-R2` version lifetime | done earlier (contaminated rows labelled) | — | see the backlog row |
| `RQ1-R3` facts per version | queued behind `RQ3-L3` | — | — |
| `RQ2-1` cumulative ablation | done | `D:\Temp\rq2-parts-6fbf\rq2-parts.csv`, `.meta.json`, `rq2-parts-rounds.csv` | program `6fbf143b10` on base `a10c135273`, driver `616c6261e2` |
| `RQ2-3` agreement | to be re-read | — | the program changed, so the earlier agreement rows are stale |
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

## `RQ3-L8` as the paper's five rows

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