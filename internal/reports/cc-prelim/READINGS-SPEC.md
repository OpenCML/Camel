# CC 2027: specification of the remaining readings

This page lists every reading the paper still lacks (every `\mock{?}` in `paper/sections/05-evaluation.tex`,
`paper/supplement/s4-evaluation.tex`, `paper/tables/*.tex`, `paper/tables/gen/*.tex`, plus two figure captions).
One entry per reading. Measure exactly what the **Claim** names, on the **Path** it names. If the path cannot run,
report the failure as the reading; do not switch to the **Not** substitute.

Paths: Camel programs are relative to the Camel repo root; result paths are relative to `CC2027/eval/results/`.
`<batch>` = one directory per batch, `prelim-YYYY-MM-DD` or `final-YYYY-MM-DD`.

## 0. Protocol for every reading (DESIGN.md §2.6.1)

- **Timer.** `time::timed` wraps the work segment only. Data generation, input reading, compilation and library
  loading stay outside. Never subtract two `time::now()` readings; never use process wall time as a reading.
  Peers time the same segment: `perf_counter` (CPython), `process.hrtime` (Node), `std::chrono` (C++).
- **Rounds.** About 10 process rounds per cell, configurations interleaved within each round, round 1 dropped.
  Each process calls the segment 1+k times (k >= 9).
- **Three numbers per cell.** first = call 1 of a process (cold); steady = median of calls 2..1+k;
  start-up = whole-process wall minus the `time::timed` interval of `main`'s body in the same run.
  For `std::cpp`, start-up = translate run + clang compile + (executable wall - its `main` body); list the three parts.
- **Statistics.** Median over kept rounds, 95% bootstrap CI over rounds; a ratio is bootstrapped over paired rounds
  (same round, both legs). Record the resample count. Also record min and the full distribution.
- **Parallel cells.** Affinity mask `0x0FFF5555` (20 physical cores, one logical each), `-t 20`. Record mask,
  cores and thread count in the meta.
- **Build.** One clean current-tip Release install per batch. Meta: tree sha, dirty=no, install path, sha256 of
  `camel.exe` and `libcamel.dll`. No lane trees, no promotion builds of a dirty checkout.
- **Environment in the meta.** Load samples before/after each cell group (`% Processor Time`); committable
  memory before each run (wait if < 4 GB); `time::timed` resolution and per-call overhead (empty timed calls),
  same for the peer timers. clang: `clang++ -std=c++20 -O2 -ffp-contract=off`, version recorded. Class D:
  GEMM actually used (OpenBLAS, version, threads); PyTorch with MKL, version and threads. Versions of CPython,
  Node, clang, NumPy, PyTorch, OpenBLAS, ONNX Runtime.
- **Meta first line** = the paper's claim sentence, quoted verbatim from the entry below.
- **Nothing extrapolated.** A cell without a reading stays empty with its reason.
- **Defects are reported, not worked around.** Keep the program, the step name, the exit code and the error text.
  Do not change the program, the path or the pass to get a number.
- **Implementation field.** Every meta names the implementation of each pass and transformation it ran
  (`opt::*` Lang vs `std::cxx::*` C++; `vjp` library vs `autodiff` engine; in-program `onnx::run` vs Python ORT).

Defects referred to below (as named on the dev side): **prl-threads** (prl ran 28 workers inside a 20-core mask;
thread-count fix pending); **opt-slows-jit** (`std::opt` makes `std::jit` slower on B1); **onnx-run-resources**
(`PassEffectContainment` refusal: `onnx::run` does not declare its resources; plus `onnx::run` returning
`-7.99e-36` against `0.1875` in the chain probe); **opt-abort-grad** (`std::opt` aborts 0xC0000409 on a program
with `with_grad`, variant trace); **tiles-av** (`tiles::compile` on the training chain aborts 0xC0000005);
**quant-spec** (the int8 rule matches only constant weights; specialization of `--arg` weights into constants);
**leaks** (per-Program GraphId table copy; transpose member memo pinning graphs); **drivers-cpp-timed** (peer
drivers ran 0 of 80 steps; `std::cpp` output must time the work segment with `time::timed`);
**jgir-loop-ports** (`std::jgir` canonical export drops loop-state ports).

---

## 1. RQ1 matrix

### RQ1-M1 CPython peer, class A
- **Claim:** "On class A, `std::fvm` with `std::opt` runs 2.2--9.8x faster than ... `std::nvm`, while CPython runs `\mock{?}`x faster than that baseline." Table perf-matrix, column CPython, rows A1--A4 (`\mock{?}`). Answer RQ1: "the distance to the peers is `\mock{?}`".
- **Path:** external peer vs native engine `std::nvm`. **Program:** Camel rows in `benchmarks/rq1/matrix/programs.tsv` (A1 `a1_fib.cml`, A2 `../binary-trees/model.cml`, A3 `a3_queens.cml`, A4 `a4_permute.cml`). Peers: A3, A4 from the AWFY Python ports (are-we-fast-yet @23a67e76); A2 CLBG Python; A1 to write (same algorithm).
- **Command:** `node benchmarks/cc/paper-data/crosslang-timing.mjs` (fix it to run at the Camel row's size); Camel: `camel <prog> std::nvm`.
- **Metric:** steady `std::nvm` / steady CPython, same work segment, same size; paired by round.
- **Sizes:** the protocol size of each Camel row (fastest Camel strategy about 10 ms).
- **Not:** the AWFY harness's own sizes or its own timer loop; whole-process wall; reference.py outputs.
- **Blocked by:** drivers-cpp-timed. **Output:** `<batch>/perf-peers.csv` (+ `.meta.json`), column `cpython`.

### RQ1-M2 Node peer, class B
- **Claim:** "On class B, `std::jit` reaches 1.3--27x against Node's `\mock{?}`x." Table perf-matrix, column Node, rows B1--B4.
- **Path:** external peer vs native engine. **Program:** B1 `b1_mandelbrot.cml`, B2 `../nbody/model.cml`, B3 `../spectral-norm/model.cml`, B4 `b4_sieve.cml` (paths in `programs.tsv`). Peers: AWFY JS ports (B1, B2, B4), CLBG JS (B3).
- **Command / metric / sizes:** as RQ1-M1, Node with `process.hrtime` around the segment.
- **Not:** AWFY harness sizes; Node whole-process time.
- **Blocked by:** drivers-cpp-timed. **Output:** `<batch>/perf-peers.csv`, column `node`.

### RQ1-M3 Handwritten C++ (clang) peer, classes A and B
- **Claim:** "On classes A and B, `std::cpp` reaches 3.5--572x against `\mock{?}`x for handwritten C++ compiled by clang." Table perf-matrix, column clang, rows A1--B4.
- **Path:** external peer. **Program:** AWFY/CLBG C++ ports for A2--B4; A1 to write.
- **Command:** build with `clang++ -std=c++20 -O2 -ffp-contract=off`; `std::chrono` around the segment.
- **Metric / sizes:** steady `std::nvm` / steady clang, same size as the Camel row.
- **Not:** g++; `std::cpp` emitted code as the "handwritten" peer; executable whole-process time.
- **Blocked by:** drivers-cpp-timed. **Output:** `<batch>/perf-peers.csv`, column `clang`.

### RQ1-M4 `std::prl` columns
- **Claim:** "On class C, `std::prl` reaches `\mock{?}`x". Table perf-matrix, columns `std::prl` -opt and +opt, all 16 rows (`\mock{?}`).
- **Path:** native engine `std::prl`. **Program:** `programs.tsv` rows; C3 `benchmarks/parallel/cases/kfold.cml`; D1/D3 `benchmarks/cc/paper-data/mlp-e-size.cml` (n=2048, n=64); D2 `benchmarks/cc/paper-data/image-pipeline.cml`.
- **Command:** `camel <prog> [std::opt] std::prl -t 20`, mask `0x0FFF5555`, interleaved with the other strategies.
- **Metric:** steady `std::nvm` / steady `std::prl`. Also record busy cores (process CPU time over the segment / segment wall).
- **Sizes:** class C at the size that shows its parallelism, fastest strategy >= 10 ms; D at its defined sizes.
- **Not:** the old max-of-three medians; 28-thread or unpinned runs; whole-execution-pass time (`--time-phases` pass row).
- **Blocked by:** prl-threads, leaks. **Output:** `<batch>/perf-prl.csv`.

### RQ1-M5 `std::jit` with `std::opt`, and the `std::opt` ratio on `std::jit`
- **Claim:** Table perf-matrix, B1 `std::jit` +opt (`\mock{?}`). "On `std::jit` the ratio is `\mock{?}`x." (ratio = time without `std::opt` / time with it, classes A to C).
- **Path:** native engine `std::jit` after the `std::opt` stage (C++ passes by default; record which).
- **Command:** `camel <prog> std::jit` and `camel <prog> std::opt std::jit`, interleaved.
- **Metric:** steady -opt / steady +opt per row, paired; report the range over A1--C4.
- **Not:** dropping B1 from the range; `std::fvm` numbers.
- **Blocked by:** opt-slows-jit. **Output:** `<batch>/perf-jit-opt.csv`.

### RQ1-M6 Start-up row
- **Claim:** Table perf-matrix, row "Start-up (ms)": `std::cpp` -opt and +opt, CPython, Node, clang, tensor peer (`\mock{?}`).
- **Path:** native `std::cpp` translation + clang; external peers.
- **Metric:** start-up as in §0; for `std::cpp` the three parts separately and their sum; median over programs and rounds.
- **Programs:** the 12 rows A1--C4 (`std::cpp`, CPython/Node/clang per pairing); D1--D3 for the tensor peer (`mlp-e-size.pytorch.py`, `image-pipeline.numpy.py`).
- **Not:** g++ numbers (2.97--4.00 s, voided); whole-process wall as start-up.
- **Blocked by:** drivers-cpp-timed. **Output:** `<batch>/perf-startup.csv` (columns `column,ms,ms_opt`).

### RQ1-M7 Program sizes, setup facts, per-cell intervals
- **Claim:** tab:sup-programs column Size (`\mock{--}` x16); "The evaluated performance configuration is pinned to `\mock{commit}`"; versions of CPython, Node, clang, NumPy, PyTorch, OpenBLAS (`\mock{version}`); "with `\mock{number}` resamples"; "every cell of the performance matrix with its 95% interval (`\mock{table}`)".
- **Path:** facts of the matrix batch. **Program:** as RQ1-M1..M6.
- **Metric:** per row the size argument used; per cell median, CI low/high, min, n.
- **Not:** sizes from `programs.tsv bench_args` (pre-protocol); three-run medians without CI.
- **Output:** `<batch>/perf-sizes.csv`, `<batch>/perf-matrix-ci.csv`, versions in every meta.

### RQ1-M8 Graph-derived parallelism bound
- **Claim:** s4: "Monte Carlo sampling reaches 1.77x with 8 threads ... against a graph-derived bound of `\mock{?}`." "Parallel fib reaches only 0.99x despite a bound of `\mock{?}`." "A Lang library computes the bound with `view`. It divides the graph's work by its critical-path length, both counted in nodes." Fig. perf-dynamics (c) caption: "The bounds ... have no reading yet."
- **Path:** Lang library over `view`. **Program:** to write: a Lang module that walks the program graph with `view`, counts work (nodes) and critical path (nodes); run on C0--C4 (`benchmarks/parallel/cases/{markov_chain,monte_carlo,mandelbrot_rows,kfold,fib}.cml`).
- **Metric:** work / critical path, unitless, one number per program (no timing).
- **Not:** `benchmarks/cc/paper-data/bounds.mjs` (`T1/T_serial`, a time ratio); stipulated ceilings (seeds, folds, budget+200).
- **Output:** `<batch>/perf-bounds.csv` (columns `program,bound`).

### RQ1-M9 PyTorch peer on the MLP size sweep
- **Claim:** Fig. perf-dynamics (b) caption: "The ... PyTorch peer have no reading yet." (MLP from D3 to D1).
- **Path:** external peer. **Program:** `benchmarks/cc/paper-data/mlp-e-size.pytorch.py` against `mlp-e-size.cml`.
- **Metric:** training time of the same steps, `perf_counter` around the training loop; Camel side `time::timed`.
- **Sizes:** n = 32, 64, 128, 256, 512, 1024, 2048 (the sweep's points); 20 threads, mask `0x0FFF5555`, MKL threads = 20.
- **Not:** the voided `perf-e-size` rows (old idiom: gradient rebuilt every step); 16-thread runs.
- **Output:** `<batch>/perf-e-size.csv`, column `pytorch`.

## 2. RQ1 runtime cost

### RQ1-M10 The gradient graph std::macro builds, and what std::opt does to it
- **Claim:** RQ1/§4: std::macro runs the library code ahead of the run and builds the gradient graph of `loss->opt::cse->with_grad`; std::opt then optimizes that graph, which it never sees when `with_grad` runs inside the run.
- **Program:** `benchmarks/cc/paper-data/training-residual-chain.cml` (graph counts) and its timed variant `training-residual-chain-timed.cml` (step time). Differences from the §5.3 listing are stated in the page: the loop is capped at 50 steps (`&& i < 50`), `sgd` takes the learning rate explicitly, the initial parameters are read from files, and the ONNX tail of the listing is not part of this program.
- **Command:** graph counts: `camel <prog> std::macro std::stats std::nop` and `camel <prog> std::macro std::opt std::stats std::nop`, plus the per-pass log of std::opt; step time: `camel <timed> std::run`, `std::macro std::run`, `std::macro std::opt std::run`.
- **Metric:** node counts of step's graphs (forward and backward) after std::macro and after std::opt, and what std::opt did to them by pass (merges, folds, removals, inlines), from GRAPH_STATS and the pass log; steady per-step time by `time::timed` around one training step, protocol rounds, the three pipelines interleaved, ratios with 95% bootstrap CIs.
- **Not:** a build without the macro-chain fix (step would come from the `!!` arm); timings on the build host; the whole-process wall clock.
- **Output:** `<batch>/macro-gradient-graph.csv` + meta.

### RQ1-R1 Commit at 10^6 nodes
- **Claim:** "From 10^2 to 10^5 nodes, selective commit and full checking both take about 0.3 ms. At 10^6 nodes, they take `\mock{?}` and `\mock{?}`." s4: "A generated family of programs grows from 10^2 to 10^6 nodes (`\mock{family}`)."
- **Path:** runtime commit (kernel). **Program:** generated by `benchmarks/cc/paper-data/e8-commit-gen.mjs`.
- **Command:** `node benchmarks/cc/paper-data/e8-commit-cost.mjs --camel <bin> --sizes 100,1000,10000,100000,1000000 --reps 10`, once per `--commit-check tiered|all`.
- **Metric:** median(A: an `edit` block that changes one node and commits) - median(B: a `view` block that reads the same nodes and changes nothing), ns. The block design has no explicit abandonment (a block that does not want to change writes no edit), so B is the same reads without the edit and the commit; the one edit is O(1), so the difference is the commit. Building the 10^6-node program (~1400 s) is outside both spans.
- **Not:** the program-level graph counts (2/3/21/201/2001) as a timing; per-graph commit of a small program.
- **Output:** `<batch>/runtime-cost.csv` rows 1/2 at each size; meta names the family (generator + parameters).

### RQ1-R2 Version lifetime
- **Claim:** "a loop applies `opt::cse` and `with_grad` to one function for 10^5 rounds, and at most `\mock{?}` versions remain alive after any graph-space collection." s4: collection pauses "with their median and maximum (`\mock{values}`)".
- **Path:** Lang library: `with_grad` from `vjp`, `opt::cse` from `src/stdlib/opt.cml`, applied in the program each round.
- **Program:** `benchmarks/cc/probes/v1_version_live.cml`, changed to `import { with_grad } from vjp` and `f->opt::cse->with_grad` in the loop.
- **Command:** `camel v1_version_live.cml std::profile gc_stats=1 report=false std::fvm`, at the default graph-space budget and at a small fixed budget set with `--spaces graph_mb=64` (the switch that sets the graph-space limit; `--gc graph_mb` does not change it).
- **Metric:** `graph_versions_max` (reachable at collection), `graph_programs_max`, `graph_collections`, pause median/max (`graph_sweep_ms` per collection). Also working set at 10^4, 3x10^4, 10^5 rounds (must be flat to support §4.2).
- **Not:** the `autodiff` engine import (gave 44); `opt::cse` as a pipeline stage; process peak working set as a version count.
- **Blocked by:** leaks. **Output:** `<batch>/runtime-cost.csv` row 3 + `<batch>/version-lifetime.csv`.

### RQ1-R3 Facts per version
- **Claim:** s4: "Each version stores facts about its graph. The memory these facts take is reported per version (`\mock{values}`)."
- **Path:** runtime fact store. **Program:** the R2 probe, same run.
- **Metric:** bytes of fact entries per graph version (median, max), from the fact store's own counter.
- **Not:** process working set divided by version count.
- **Output:** `<batch>/runtime-cost.csv` row "facts per version".

### RQ1-R4 First execution of a new version
- **Claim:** "The first execution of a new version costs `\mock{?}`, most of it for compiling the version to bytecode."
- **Path:** native `std::fvm`. **Program:** the R2 probe (each round makes a new version and calls it).
- **Command:** profile build with `std::profile` phases; read `fvm:bytecode` and `exec:plan` spans (`first_ns`).
- **Metric:** per new version: first call time (`time::timed` on the first call of the new version) and its `fvm:bytecode` share; median over versions.
- **Not:** whole-program start-up bytecode time; a total over 12 000 versions.
- **Output:** `<batch>/runtime-cost.csv` row "first execution".

### RQ1-R5 In-program passes in the training program
- **Claim:** "In the training program, evaluating `loss->opt::cse->with_grad` takes `\mock{?}` of one training step and `\mock{?}` of the program's run."
- **Path:** Lang library (`opt::cse` Lang, `with_grad` from `vjp`), evaluated inside the program.
- **Program:** `benchmarks/cc/paper-data/training-residual-chain-timed.cml`: the training program of Fig. sup-training (`import { with_grad } from vjp`, `let step = loss->opt::cse->with_grad !! with_grad(loss)`) with `time::timed` around the chain, one steady step and the `main` body, committed so the reading is reproducible. Run with `std::run`: without `std::macro` the chain is evaluated inside the run, which is what this claim measures; with `std::macro` the run pays nothing for it (the chain is built before the run), reported beside it as the second line.
- **Metric:** `time::timed` around the chain evaluation; / one steady training step (`time::timed`); / `main` body interval. Both exclude source-to-graph compilation.
- **Not:** `benchmarks/cc/paper-data/train-timed.cml` (toy loss, `opt::cse` as a pipeline stage); the `autodiff` engine.
- **Blocked by:** leaks. **Output:** `<batch>/runtime-cost.csv` rows "chain/step", "chain/main".

### RQ1-R6 Compiler share
- **Claim:** "The compiler takes `\mock{?}` to `\mock{?}` of a complete run of the RQ1 programs." s4: "the time from source to typed graphs divided by the whole-process time of a complete run of each RQ1 program."
- **Path:** compiler front end. **Program:** the 16 matrix rows at protocol size, on `std::fvm`.
- **Command:** `camel --time-phases=<file> <prog> std::fvm`; front end = parse + compile + encode rows.
- **Metric:** front-end time / whole-process wall of the same run; min and max over the 16 programs.
- **Not:** start-up (includes passes and exit) as the compiler share.
- **Output:** `<batch>/runtime-cost.csv` row "compiler share" (one row per program).

### RQ1-R7 The runtime's own costs as a share of a run
- **Claim:** RQ1 runtime cost: "Together, commit, version management, the first execution of new versions and the passes inside the program take mock{?} of a run."
- **Program:** `benchmarks/cc/paper-data/training-residual-chain.cml`, pipeline `std::macro std::opt std::fvm`.
- **Command:** profile build, `--time-phases` and `std::profile gc_stats=1` on the same run; the same pipeline on the Release build for the whole-run time only.
- **Metric:** the sum of commit time, graph-space collection (version management), the first execution of each new version (plan and bytecode), and the passes the program itself calls (in this pipeline they run in the std::macro stage), divided by the whole-process time of the same run; median of protocol rounds with the 95% bootstrap CI. Each of the four parts is reported beside the sum. The Release whole-run median is reported beside the profile one, with a line saying whether they differ by more than the CI.
- **Not:** a sum taken from different runs; timings on the build host.
- **Output:** `<batch>/runtime-share.csv` + meta.


## 3. RQ2

### RQ2-1 Training program, cumulative ablation
- **Claim:** "Applying `jit::compile` to the `#jit` function changes the scalar features from 1.9 ms to `\mock{?}` ms. Adding `tiles::compile` for the `#gpu` network changes tensor operators from 137 ms to `\mock{?}` ms and adds `\mock{?}` ms of device transfer." "The complete run takes `\mock{?}` ms." Answer: "The two tags change the training run from 143 ms to `\mock{?}` ms". tab:sup-parts, training rows C0--C3 and `std::jit` automatic, columns Read, Scalar, Tensor, Inference, Hand-off, Total.
- **Path:** native `jit::compile`, native `tiles::compile` (GPU), base `std::fvm`; training uses the `vjp` library `with_grad`.
- **Program:** `benchmarks/rq2/four_stage.cml` matching Fig. sup-training (today it imports `with_grad` from `autodiff` and times with `now()`: fix both); data `benchmarks/rq2/make_data.py`.
- **Command:** C0 `camel P std::fvm` (tags ignored); C1 `camel P jit::compile std::fvm`; C2 `camel P jit::compile tiles::compile std::fvm`; C3 = C2 + in-program `onnx::run`; auto `camel P std::jit` (untagged). Same prefix in all.
- **Metric:** `time::timed` per part per run, ms; Hand-off = device transfer (C2) or ORT hand-off (C3).
- **Not:** `std::jit` as C1 (the old ablation.py config); `tiles::compile std::jit` as C2; Python-driven ORT as C3.
- **Blocked by:** tiles-av, onnx-run-resources. **Output:** `<batch>/local-rewrite.csv`.

### RQ2-2 `onnx::run` against the direct call
- **Claim:** "It takes `\mock{?}` ms on `std::fvm` against 2.1 ms for the direct call". Answer: "Handing the small trained network to ONNX Runtime makes inference `\mock{?}`x slower than the direct call."
- **Path:** native ONNX export (`onnx::model`) + in-program `onnx::run`, inside the training program.
- **Program:** the training program after training (`onnx::model(func (v) { mlp<p>(v) }, x)!`, `onnx::run<model>(tx)!`).
- **Metric:** `time::timed` around `onnx::run<model>(tx)`; model build reported separately; ratio to the timed direct `mlp<p>(tx)`, paired.
- **Not:** a standalone program (e.g. `benchmarks/rq2/c3_onnx_run.cml`) in place of the training run's own inference; weights other than the trained ones; Python ORT; `--time-phases` pass rows.
- **Blocked by:** onnx-run-resources. **Output:** `<batch>/local-rewrite.csv` (C3 rows) + `<batch>/onnx-run-vs-direct.csv`.

### RQ2-3 Agreement tolerance
- **Claim:** s4: "floating-point outputs agree within `\mock{tolerance}`."
- **Path / Program:** RQ2-1 runs, all configurations against C0.
- **Metric:** max absolute and relative difference of every float output per configuration; discrete outputs and effect traces compared exactly (pass/fail).
- **Output:** `<batch>/local-rewrite-agreement.csv`.

### RQ2-4 HotSpot parts
- **Claim:** "The effect of tagged scalar control and the transfer cost are `\mock{?}`." tab:sup-parts HotSpot rows C0, C1, C2, `std::jit` automatic (Read, Scalar, Tensor, Hand-off, Total).
- **Path:** native `jit::compile`, `tiles::compile` (CUDA).
- **Program:** `benchmarks/rq2/hotspot/hotspot.cml` (+ `reference.py`, `check.py`; on a lane, not on develop at spec time).
- **Command:** as RQ2-1, without C3; 512x512 grid, two steps (see decision 3).
- **Metric:** `time::timed` per part; transfer = host<->device copies; scalar effect = C1 Scalar vs C0 Scalar, paired.
- **Not:** the stencil-only steady number (4.3/7.5 ms) as the part table.
- **Output:** `<batch>/local-rewrite.csv` (program=hotspot).

### RQ2-5 Local versus whole-program optimization, raw intervals
- **Claim:** "On `std::fvm` ... the unoptimized, whole-program-optimized and hot-function-optimized runs take 61 ms, 38 ms and `\mock{?}`." "On `std::nvm` they take `\mock{?}`, `\mock{?}` and `\mock{?}`."
- **Path:** Lang library chain in the program: `hot->opt::fold->opt::cse->opt::inline->opt::dce`; whole-program `std::opt` on the command line.
- **Program:** class A program with hot `steps` calling `next` in a loop (to write, or reuse `v2_helper.cml` from `prelim-2026-12-03/optimizer/`); three variants: indirect (calls through a function value, no chain), whole (`std::opt`), local (chain, then call).
- **Metric:** `time::timed` around the hot workload after the chain returned; steady, both engines.
- **Not:** the direct-call "plain" variant as unoptimized; `hot_only.cml` (profile-driven selection); timing that includes the chain.
- **Output:** `<batch>/local-opt.csv`.

### RQ2-6 Pass time: in-program chain versus whole-program `std::opt`
- **Claim:** "The in-program chain itself takes `\mock{?}`, compared with `\mock{?}` for whole-program `std::opt`."
- **Path:** Lang `opt::*` chain in the program vs the `std::opt` stage (record its implementation).
- **Program:** RQ2-5 program.
- **Metric:** chain: `time::timed` around the chain call (2nd and later calls; first call reported apart); `std::opt`: its `--time-phases` pass row. Loading and compiling the `opt` module reported separately, excluded from both.
- **Not:** process wall difference between runs.
- **Output:** `<batch>/local-opt.csv` (columns `chain_ms`, `whole_opt_ms`, `opt_load_ms`).

### RQ2-7 N3: two callers of the same pass
- **Claim:** "The two uses give agreeing results on `\mock{?}` of `\mock{?}` programs." s4: "N3 applies `std::opt` in two ways to the same `\mock{corpus}`." Answer: "their result agreement is `\mock{?}`."
- **Path:** one implementation, two callers: the Lang passes named on the command line (`opt::fold opt::cse opt::dce`) vs the same passes applied in the program to one selected function.
- **Program:** corpus `test/cases/opt` programs whose base run exits 0 (E3 denominator) unless decided otherwise (decision 4); `prelim-2026-12-03/optimizer/n3_many.cml` for the 42-graph check.
- **Metric:** per program: outputs agree under the RQ2 rules (yes/no); per function: `std::jgir canonical=true` isomorphism; other graphs unchanged. The 42-graph isomorphism is already measured correctly (`optimizer/sharp-da7c07491f8a/n3-cli-vs-inprogram-isomorphism.csv`, CLI vs in-program, 42/42); what remains is the per-program result agreement.
- **Not:** `std::cxx::*` vs `opt::*` (two implementations; that table, `n3-cxx-vs-lang-isomorphism.csv`, is the optimizer-agreement reading, not N3); inline before/after probes; DOT text equality.
- **Blocked by:** jgir-loop-ports. **Output:** `<batch>/n3.csv` + `<batch>/n3-isomorphism.csv`.

### RQ2-8 Facts of the RQ2 programs
- **Claim:** s4: "ported from public code (`\mock{source}`)"; "(`\mock{data set and sizes}`)"; "iterates a stencil over a grid of `\mock{size}`".
- **Program:** `benchmarks/rq2/four_stage.cml` header, `make_data.py`; `hotspot.cml`.
- **Metric:** text facts: upstream repo + commit of the port; data set name, N, D, steps, seed, test size; HotSpot grid and steps.
- **Output:** `<batch>/rq2-programs.meta.json`.

## 4. RQ3 optimizer

### RQ3-O1 Saturation with extraction
- **Claim:** "On the five measured programs both strategies reach graphs with the same number of nodes, and saturation with extraction takes `\mock{?}` s per program." s4: "`extract` selects one form by node count (`\mock{rounds}`)."
- **Path:** Lang library: `opt::saturate` then `rewrite::extract cost=rules::nodes`, rules `src/stdlib/rules.cml`; greedy = `opt::algebra` (rewrite). C++ `std::cxx::saturate` only as a labelled second row (decision 2).
- **Program:** spectral_norm, svm, p1_matmul_chain, p2_mlp_forward, p3_elementwise_chain (as in `prelim-2026-12-02/paper-data/rewrite-eqsat.meta.json`); `benchmarks/cc/paper-data/rewrite-timed.cml`.
- **Metric:** node count after each road; saturation+extract time (pass row) per program, s; rounds to fixpoint (canonical jgir sha unchanged); outputs agree.
- **Not:** C++ passes unlabelled; time including module load.
- **Output:** `<batch>/rewrite-eqsat.csv`.

### RQ3-O2 Per-stage optimizer time and run-time ratios
- **Claim:** Fig. rewrite-quality (b) caption: "The two time measures have no reading yet." (Lang/C++ optimizer time per stage; run time of the program each optimized, Lang/C++.)
- **Path:** Lang `opt::fold|cse|dce|inline` vs `std::cxx::fold|cse|dce|inline`.
- **Program:** `test/cases/opt`, programs whose base run exits 0. Recipe: `prelim-2026-12-02/paper-data/rewrite-native-timing-recipe.cn.md`.
- **Metric:** time_ratio = Lang pass bucket / C++ pass bucket (2nd call; module load excluded and reported); run_ratio = `std::fvm` bucket after Lang / after C++; median of per-program ratios; programs with run < 1 ms counted and excluded.
- **Not:** totals including the 5x `opt` module reload as pass time.
- **Output:** `<batch>/rewrite-native.csv` (columns `time_ratio`, `run_ratio`).

## 5. RQ3 libraries

### RQ3-L1 N2, row-wise semantics (`array::vmap`)
- **Claim:** s4: "The row-wise semantics check compares `array::vmap(f)` with a hand-written per-example map on `\mock{?}` programs."
- **Path:** Lang `array::vmap`. **Program:** N2 corpus (`test/plans/probe/n2.plan.toml` per 12-03 metas; not on develop at spec time: locate or write).
- **Metric:** count of programs; per program max abs difference vs the per-example map.
- **Not:** counting these as `transforms::vmap` results.
- **Output:** `<batch>/n2.csv` (check=rowwise).

### RQ3-L2 N2, general batching (`transforms::vmap`)
- **Claim:** "N2 compares batching with per-example evaluation on `\mock{?}` programs. ... programs with loops, branches, ReLU or reductions are rejected by name, `\mock{?}` in all, and the others agree within `\mock{?}`." Table libraries, Batching: "agree within `\mock{?}`". s4: "applies `transforms::vmap` ... to `\mock{?}` programs whose loop counts and selected branches can differ between examples."
- **Path:** Lang library `transforms::vmap` = `reinterp<rulesets.vmap>` (`src/stdlib/rulesets/vmap.cml`).
- **Program:** N2 corpus, including per-example loop counts, differing branches, function-value calls.
- **Metric:** total programs; rejected (construct + diagnostic, kept in denominator); accepted: max abs error vs per-example evaluation; JAX `vmap` where supported.
- **Not:** `array::vmap`; the elementwise speed-up probe (`batch_vmap.cml`); dropping rejected programs.
- **Output:** `<batch>/n2.csv` (check=transform).

### RQ3-L3 N1 commit count
- **Claim:** "N1 checks composition along the training chain ... Every one of its `\mock{?}` commits succeeds."
- **Path:** the N1 chain as listed in tab:implementations (record each step's implementation).
- **Program:** the training program with the full pipeline `jit::compile tiles::compile std::fvm`.
- **Command:** profile build, `"std::profile commit_check_counts=true"`.
- **Metric:** commit events and their outcomes over the whole run.
- **Not:** `commit-counts/n1_chain.cml` (toy chain, no `tiles::compile`); runs without `tiles::compile`.
- **Blocked by:** tiles-av. **Output:** `<batch>/n1-commits.csv`.

### RQ3-L4 Quantization through `--arg` on the trained network
- **Claim:** "In the second run, the quantized weights have largest absolute error `\mock{?}` within the declared `\mock{s/2}` bound, and the network's output error is `\mock{?}`." tab:library-implementation, Quantization: "error against the float result `\mock{?}`".
- **Path:** Lang rule `src/stdlib/rulesets/int8.cml` applied with `network->rewrite<[matmul_int8]>` after `std::opt` specialized the `--arg` weights.
- **Program:** the training program's trained weights (saved), second run binding them with `--arg`.
- **Command:** `camel --arg w1=... --arg w2=... <second-run>.cml std::opt std::fvm`.
- **Metric:** per layer max |q - w| and s/2 (s = max|w|/127) and their ratio; output: max abs and max relative difference vs the float network on held-out inputs.
- **Not:** numpy (`quant.py`); the 8-16-4 toy network; product error compared against the weight bound; literal weights.
- **Blocked by:** quant-spec, opt-abort-grad. **Output:** `<batch>/n1-quant.csv`.

### RQ3-L5 N4: full Lang library chain with in-program ONNX
- **Claim:** Answer RQ3: "N1 checks the measured optimization and execution chain, while the full `\lang{}` library chain has outcome `\mock{?}`."
- **Path:** Lang `opt::cse` -> Lang `with_grad` (`vjp`) -> native `onnx::model` -> in-program `onnx::run`, one program, each step consuming the previous step's committed graph.
- **Program:** the training program (Fig. sup-training).
- **Metric:** per step: ran / refused (error text), implementation, node counts before/after; gradient vs finite differences and JAX; `onnx::run` output vs `std::fvm` forward, max abs (float32) on the trained network.
- **Not:** the `autodiff` engine; Python ORT; forward-only export; C++ `std::opt` specialization as library evidence.
- **Blocked by:** onnx-run-resources, opt-abort-grad. **Output:** `<batch>/n4-chain.csv`.

## 6. Stage faults

No `\mock` remains in `tab-stage-faults.tex`, `tables/gen/stage-faults-*.tex` or the s4 fault paragraphs.

## 7. Needs paper-side decision

1. RQ1 Answer: "Commit, version management, first executions of new versions and in-program passes take `\mock{?}` of the run time." No program or denominator is named, and version management is reported as a count (RQ1-R2), not a time.
2. Rewriting strategies (RQ3-O1): tab:implementations and s4 ("Both strategies run as the native C++ passes in these readings") name the C++ passes; the D8 ruling asks for Lang `opt::saturate`. The paper must say which path the reading stands for.
3. HotSpot: s4 "iterates a stencil over a grid of `\mock{size}` until convergence" against RQ2 "On a 512x512 grid over two steps". Which run configuration the part table uses.
4. N3 corpus (`\mock{corpus}`): which program set; this spec defaults to `test/cases/opt` (base exit 0).

### SUP-1 A macro that reads a configuration file
- **Claim:** supplement: a `#macro` reads a configuration file before the run and builds the code that handles run-time input from it; with `std::macro` the file is read exactly once, in the macro pass, and the output equals the run without it.
- **Path:** `std::macro` evaluating a `#macro` call whose argument is a constant; the effect (the file read, and a print beside it) happens when the macro is evaluated.
- **Program:** `benchmarks/cc/paper-data/macro-reads-config.cml` with `macro-reads-config.txt`.
- **Command:** `camel <prog> std::run`; `camel <prog> std::macro std::nop`; `camel <prog> std::macro std::run`; `camel <prog> std::macro std::opt std::run`; each with `std::stats std::nop` in place of the run for the graph counts.
- **Metric:** the lines each command prints (the `reading` line twice without `std::macro`, once with it, and only it under `std::nop`); the two scores; `direct_calls` before and after `std::macro` and after `std::opt`. No timing.
- **Not:** a build whose tree is not the tip that holds the program.
- **Output:** `<batch>/macro-reads-config.txt` (the captured lines) + meta.

## 8. Values the paper cites that the entries above did not claim

### RQ1-M0 Matrix cells
- **Claim:** tables/gen/perf-matrix-rows.tex: the median of each strategy on each row (plain and with std::opt), the values no other M entry claims.
- **Files:** `rq1-matrix/matrix-resized-prelim-b1.csv`, `rq1-matrix/matrix-resized-prelim-b2.csv` (same batch as RQ1-M7)
- **Note:** the opt columns follow RQ1-M5 (void until the time::timed drivers re-read); the prl columns follow RQ1-M4 (void).

### RQ1-M11 Re-read of the +opt cells after the specialization fix
- **Claim:** tables/gen/perf-matrix-rows.tex: the nvm, fvm and cpp cells with std::opt of rows A1, B1 and C2.
- **Files:** to come: one re-read on the tip that holds the opt specialization fix, same protocol as RQ1-M7
- **Note:** separate from RQ1-M5 because these three rows changed with the fix, not with the timing boundary.

### RQ1-M12 Figure 7(a): the B1 size sweep
- **Claim:** data/gen/perf-b1-size.csv: B1 at sizes 50 to 1600 on nvm, fvm, jit and cpp.
- **Files:** `perf-b1-size.csv`, `perf-b1-size-cpp.csv`
- **Note:** whole-process wall clock including start-up and compile, as the figure states; the cpp column carries a constant clang compile of about 1.6 s (supplement s4:137). The sweep ran std::opt in front of every cell (`size-sweep.mjs --opt 1`) on a tree from before the opt specialization fix, so it is void until re-read on a tip with the fix.

### RQ1-M13 Class D against PyTorch and NumPy
- **Claim:** sections/05-evaluation.tex:53: the large MLP D (n=2048) on fvm against eager PyTorch, the small MLP D3 (n=64), and the image pipeline D2 against NumPy.
- **Files:** `perf-matrix.csv` (the D rows of the matrix batch); `perf-e-size.csv`, `perf-e-size-refill.csv` for the size sweep
- **Note:** the matrix batch records no CPU mask for the PyTorch runs (16 threads, unpinned) and its tree is inferred from the runbook, not written in the file; void until the D rows are re-read with the mask written in the meta (threads no more than the physical cores in the mask).

### RQ3-O3 The Lang optimizer against the C++ passes
- **Claim:** sections/05-evaluation.tex:76 and tables/tab-libraries.tex:15: the share of functions whose graphs are isomorphic.
- **Files:** `optimizer/sharp-da7c07491f8a/n3-cxx-vs-lang-isomorphism.csv`
- **Note:** isomorphism by std::jgir canonical form.

### RQ3-O4 Rewrite quality
- **Claim:** the rewrite-quality figure: saturation with extraction against the native greedy passes.
- **Files:** `rewrite-eqsat.csv`, `rewrite-native.csv`
- **Note:** the native timings follow `rewrite-native-timing-recipe.cn.md`.

### RQ3-L6 Differentiation: correctness and cost
- **Claim:** tables/tab-libraries.tex:17 (largest errors against central finite differences and JAX) and sections/05-evaluation.tex:78 (a gradient against its forward runtime).
- **Files:** `lib-compare/deriv.csv`, `lib-compare/redo/lib-compare-big-grad-rev.csv`
- **Note:** the big-gradient rows are the JAX comparison; the summary CSVs beside them carry the low-load and quiet re-reads.

### RQ3-L7 ONNX export coverage and error
- **Claim:** tables/tab-libraries.tex:23,29 and tables/gen/libraries-rows.tex:6: programs received, models exported, models comparable, largest difference.
- **Files:** `lib-compare/lib-compare-onnx-check.csv`
- **Note:** the in-program onnx::run path is RQ3-L5, not this entry.

### RQ3-L8 Library sizes
- **Claim:** tables/gen/libraries-rows.tex: lines of Lang and of C++ per library.
- **Files:** to come: `benchmarks/cc/paper-data/e3_loc.py` on the frozen tip
- **Note:** a count, not a timing.

### FAULT-1 Injected stage faults
- **Claim:** tables/gen/stage-faults-injected.tex, sections/05-evaluation.tex:36 (72 refused) and supplement s4:118 (7 to 9 times).
- **Files:** `fault-injection/fault-shapes-by-stage-b2.csv`, `fault-injection/fault-stages-b2.csv`
- **Note:** read by the prelim driver; the final batch is a re-run of both tiers on the tip (driver `test/tools/faultshapes/inject.py`).

### FAULT-2 Root causes of the differential tests
- **Claim:** tables/gen/stage-faults-roots.tex and supplement s4:105,116 (500 programs, 13 groups, 11 reduced, 2 on one strategy only).
- **Files:** archive `CC2027/eval/results/29ea0a011/` (`e9_summary.json`, `e9_reduced.json`, `e9_reduced/`)
- **Note:** outside this directory; listed here so the paper's values have an entry.

### TILES-1 Tiles against PyTorch CUDA
- **Claim:** supplement s4:141: C2 step time against PyTorch CUDA, agreement of losses and final parameters, bytes transferred per window.
- **Files:** on the Tiles branch until it merges: `internal/reports/cc-prelim/tiles-c2-standard-b100-*.json` and `.meta.json`, `tiles-c2-*-cuda-timeline-20261203.cn.md`; scripts `benchmarks/e16gpu/c2_*.py`
- **Note:** prelim on a shared workstation; the official run is in the freeze window.

### RQ3-L9 N1 chain against the C++ engine
- **Claim:** supplement s4:190: adding tiles::compile keeps the training chain's outputs within 1.0e-6 of the CPU run (C2 on the GPU against C0 on std::fvm, the autodiff engine).
- **Files:** to come from the C2 cell of RQ2-1 on a clean tip (the Tiles side measures it); the earlier figure, 1.01e-06 in archive `prelim-2026-12-03/train-chain/NOTES.md` item 4, came from a dirty build of a checkout readings are not taken from, so it is not cited.
- **Note:** the agreement is read from the same run as the C2 cell.

### RQ1-PEERS-SCALE Table 2 scale-up for A1-A4 and B2
- **Claim:** "RQ1 table 2 scale-up (upper half) and the two clang cells below 1 ms": A1 at n=35, B2 at 33300 steps, A3 at n=12 (14200 solutions) and A4 at n=9 (6235301 permutations), each cell at or above 10 ms with the clang cell of A1 and of B2 above 1 ms, measured on the in-tree AWFY ports rather than extrapolated. A2 keeps its size.
- **Files:** `readings-1204/peers-scale/perf-peers.csv`, `readings-1204/peers-scale/perf-peers.meta.json`, `readings-1204/peers-scale/README.cn.md`
- **Note:** preliminary, workstation window. The install is the backend-speed lane's (rev da01878ebe, Release, dirty=false); its tip differs from the current one by the Tiles fusion and by benchmarks and documentation, none of which is on either timed path. The two groups' core masks never overlap the readings lane's 0x0055.

### RQ2-FREEZE-TWO-ITEMS HotSpot's second step, and the library form of the mnist gpu programme
- **Claim:** "freeze tree: hotspot second-step upload and sync, and the library form of the mnist gpu programme": after the fixes on that tree HotSpot's C2 arm uploads 0 B and synchronises 0 times in its second step (7 kernels per step), and `train_gpu_lib.cml` exits 0 in both the C0 and the C2 arm.
- **Files:** `readings-1204/freeze-two-items/hotspot-c2-profile.txt`, `readings-1204/freeze-two-items/train-gpu-lib-four-stages.csv`, `readings-1204/freeze-two-items/freeze-two-items.meta.json`
- **Note:** preliminary, on the freeze tip; the counters and the millisecond column come from a self-built profile install (RelWithDebInfo) and are not set beside Release numbers.

### TILES-1-CUDA TILES-1 programme against PyTorch eager CUDA, one window
- **Claim:** "TILES-1 programme versus PyTorch eager CUDA, same window alternating": on the standard workload (batch 100, 129 steps, warmup 4, 10 alternating pairs) the whole loop is 542.64 ms in Camel against 1086.23 ms in PyTorch eager CUDA; the driver itself reports the whole loop not comparable, so the number is cited with that reservation.
- **Files:** `readings-1204/tiles1-vs-pytorch-cuda/tiles1-vs-pytorch.csv`, `readings-1204/tiles1-vs-pytorch-cuda/c2-cuda-first.json`, `readings-1204/tiles1-vs-pytorch-cuda/c2-cuda-windowed.json`, `readings-1204/tiles1-vs-pytorch-cuda/tiles1-vs-pytorch.meta.json`
- **Note:** preliminary, second round (load 21.9 per cent). The data is the synthetic stand-in (no mnist.npz on the machine); two installs are kept apart, timing Release 5f76e14489080e87 and counters profile 405f62a6a0e6bd86, whose trees differ only in that lane's report files.

### RQ1-TABLE2-LOWER Table 2's lower half at the sizes the floors demand
- **Claim:** "table 2, lower half, every single-threaded cell above its floor at the row's new size": for B3 at n=480, B4 at size=2500 rounds=1800, C0 at states=64 steps=2400, C1 at m=8000, C2 unchanged, C3 at n=2000 epochs=150 and C4 at n=34, the eight Lang cells of each row (every back end without and with `std::opt`) reach 10 ms, the clang cell reaches 1 ms, and the CPython, Node and clang peers are measured in the same window rather than carried over from the old scale.
- **Files:** `readings-1204/table2-lower/cells.csv`, `readings-1204/table2-lower/peers.csv`, `readings-1204/table2-lower/peers-b4-700.csv`, `readings-1204/table2-lower/table2-lower.meta.json`, `readings-1204/table2-lower/README.cn.md`
- **Note:** preliminary, workstation window, core mask `0x0055`, `High`, load 31-32 per cent. B3's clang cell is not a runner step: its body is 6.89 ms (48.44 ms at n=480 against 41.55 ms at n=1). B4's Node cell reads 4.1423 ms at 700 rounds only after the in-tree AWFY copy is given a rounds entry, because the peer's inner loop is the source constant 1; the row now runs 1800 and that re-measure is still pending, so the 700-round number is not the row's cell. B3's CPython and clang peers are web-page artefacts, its Node file is not in the mount, B4's CPython exits 1 and its clang does not compile, so those four old-window numbers are not this window's readings. C0's Node cell is 10.3156 ms, three per cent above the floor.

### RQ1-MATRIX-SCALE-UP Table 2's upper half at the sizes the floors demand
- **Claim:** "table 2, upper half, each cell above its floor at the row's new size": A1 at n=35, A3 at n=12, A4 at n=9 and B2 at 240000 steps, with the eight Lang cells of every row at or above 10 ms (the tightest is A1's cpp without opt at 20.2 ms) and B2's three peers measured at the same 240000 steps: CPython 803.1982 ms, Node 11.5616 ms and clang 7.0515 ms.
- **Files:** `readings-1204/matrix-scale-up/matrix.csv`, `readings-1204/matrix-scale-up/matrix-runs.csv`, `readings-1204/matrix-scale-up/floor-check.txt`, `readings-1204/matrix-scale-up/README.cn.md`
- **Note:** preliminary, workstation window, core mask `0x1500`, `High`, load 2-79 per cent. `expected/<id>-bench.txt` is named by the size word and is only generated when missing, so raising a row leaves the old scale's reference in place and every cell comes back `different` with no median; every raised row was regenerated with `reference.py`. B2's Node cell is a source constant inside the peer, so the row's size was set by that cell: 33300 gives 1.5410 ms, 220000 gives 9.9994 ms (0.6 us short of the floor, superseded), 240000 gives 11.5616 ms. `floor-check.txt` reads all 50 cells and finds none short.

### RQ3-D2-NEW-CONSTANTS Row D2 on the repaired input table
- **Claim:** "row D2's time on the repaired input table, the number the paper divides by NumPy's 107.39 ms": `std::nvm` 29.33 ms, `std::fvm` 29.10 ms and `std::jit` 28.92 ms without `std::opt`, against NumPy's 107.39 ms that is 3.66x, 3.69x and 3.71x, and `std::cpp` refuses the graph on `tensor:eye` rather than running slowly.
- **Files:** `readings-1204/d2-new-constants/d2-new-constants.csv`, `readings-1204/d2-new-constants/d2-raw.csv`, `readings-1204/d2-new-constants/d2-cpp-refused.txt`, `readings-1204/d2-new-constants/d2-new-constants.meta.json`, `readings-1204/d2-new-constants/README.cn.md`
- **Note:** preliminary; the input table is the repaired one in the programme's header (`eye*0.5 - 0.015625`), because the old table's output is identically zero and its timing would be optimised away. Six runs per cell with the first dropped, one thread, core mask `0x4000`, `High`, so the window's jitter is bigger than the three back ends' differences; the run is on the lane's own Release install built from the freeze tip `478091964e` (`camel.exe` sha256 723d5c0415a6...), not on the owner's checkout. NumPy's side is `readings-1204/peers-identity/peers-identity.cn.md` section 4: `pipeline_ns` 107.39 / 107.07 / 109.11, median 107.39, one warm-up plus three.
## RQ3 cases

### RQ3-C1-JAX-REWRITE Case 1: what the loops whose count the data decides cost JAX's reverse mode in writing
- **Claim:** RQ3 case 1: a tracing system needs the three programs (variable-length RNN, adaptive-step ODE, early-stopping training) rewritten as `lax.scan` with a bound fixed ahead and a mask; the Lang programs are differentiated as written.
- **Command:** compare the `*_eager` and `*_scan` bodies of `benchmarks/rq3/autodiff/jax_programs.py` (blank and comment lines dropped) with diff.
- **Output:** `readings-1204/rq3-jax-rewrite/jax-rewrite.csv`

### RQ3-C1-COST Case 1: gradient time over forward time on the three programs
- **Claim:** RQ3 case 1: the gradient/forward ratio of the three programs, Lang (the library's `with_grad`, `from vjp`) and JAX (the `lax.scan` form under `jax.jit`), same machine and window; replaces the three-layer perceptron's 6x against 2-3x.
- **Command:** `benchmarks/rq3/autodiff/timing.py` on the workstation (its own steps 1-4).
- **Output:** a CSV of per-program medians and ranges for both systems, with a meta naming tree, machine and JAX version.

### RQ3-C2-CHAIN Case 2: the whole chain on the MNIST-scale training program
- **Claim:** RQ3 case 2: on the section 5.3 program (`benchmarks/rq2/mnist`, the listing's one-line form, the library's `with_grad`), the gradient's largest difference from JAX, whether `onnx::run` agrees with `std::fvm`, and whether each commit succeeds and how many there are (the profile build's count, no prints in the program).
- **Command:** the training program with `std::macro`, `--trace transforms` off; the commit count from the profile build's `[commit-check-count]` lines.
- **Output:** one CSV row per check, with a meta.

### RQ3-C2-GPU Case 2: the C2 setting on the MNIST-scale program
- **Claim:** RQ3 case 2: the C2 setting (`#gpu`) on the new program, written as the target version; read once the library's transpose graph is built at macro time and the GPU keeps its tensors across steps, and until then the place where it stops, quoted.
- **Command:** the C2 variant of the program on the workstation.
- **Output:** the reading, or the refusal or the per-step transfer count that shows where it stops.

### RQ3-L6-PROBES Differentiation: the probe programs against the engine
- **Claim:** supplement table of libraries, differentiation row: how many of the 20 probe programs the library answers as the engine does, how many it refuses, and that none is answered wrongly.
- **Command:** the same 20 probes as the earlier reading (library `with_grad` from `vjp.cml` against the engine's), on std::nvm and std::fvm, on the current tip.
- **Output:** a per-probe CSV (equal / refused with the refusal's text / wrong with both gradients) and a meta.

### RQ2-FIG3 Figure 3: the graphs of the macro-gradient program
- **Claim:** figure 3 draws the program's graphs before the macro, after the macro and after `std::opt`, and its two sentences say what the error branch reads and that both arms are constants after the macro.
- **Command:** `std::gir_regions` before and after `std::macro` and after `std::macro std::opt`, and the run with the transform trace, on the current tip.
- **Output:** the three DOT files, the trace, and a meta naming tip, build and host.

### RQ1-PEERS-ID Table 2: the peers print what the Lang rows print
- **Claim:** each peer in Table 2 does the row's work: the C rows print the same value as the Lang program bit for bit, A2 the same six lines, D2 the same convolution digests and a tail within f32 rounding, D1 and D3 the same losses within f32 rounding.
- **Command:** every peer once through peer-timing.mjs at the matrix row's size, the Lang row under std::fvm, the printed values compared.
- **Output:** a CSV of the printed values per implementation with the criterion per row, and a meta.

### SUP-NEIGHBOURS Supplement: the same pipeline in JAX and PyTorch 2
- **Claim:** the supplement's comparison of the section 5.3 pipeline across Lang, JAX and PyTorch 2: which steps each framework writes as they are, which it needs rewritten and how much, which it does not support, the representations each step passes through, and whether the steps compose in one program.
- **Command:** benchmarks/cc/neighbours/mnist-pipeline/{jax,pytorch}/pipeline.py --step 1..6 --form original|rewritten, with the versions printed from the imports.
- **Output:** a step-by-step CSV with the original error or warning text, the gap kind (framework or environment), timings for reference, and a meta.
