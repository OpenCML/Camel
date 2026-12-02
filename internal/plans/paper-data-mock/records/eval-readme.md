# CC 2027 evaluation harness

Measurement harness for the evaluation section of the CC 2027 paper (plan E1-E10 at the head of
`sections/05-evaluation.tex` of the earlier tool paper, in git history at `fa5413622:CC2027/paper/`; see `../legacy/`). This directory holds the scripts, the raw data of one
**dry run** on a pinned build, and the summaries. The dry run was made on a machine shared with the development side;
timings from it are not for the paper, and the scale of two experiments was reduced (stated per experiment).

## Pin and environment

- Pin: Camel commit `adb67e0812416d119bfd37f31531d9400d972e9e` (develop, 2026-11-01), installed at `/work/pins/adb67e081`
  in the docker container `camel-lanes`; source tree of the pin at `/work/lanes/semfront` (read only, never built, never written).
  The pin's own fast layer (8175 total, 8161 pass, 0 fail, 12 skip, 2 known) was reported by the development side; it was not re-run here.
- `results/adb67e081/env.json`: `lscpu` summary (Intel Core Ultra 5 125H, 18 logical CPUs, WSL2 kernel 6.18), `uname`, Ubuntu 24.04,
  clang++ 19.1.1 (no g++), Python 3.12.3, node 20.18.1, numpy 2.4.6, onnxruntime 1.30.0, onnx 1.23.0, lizard 1.24.3, JAX not installed,
  the pin's `build-info.json`, the load average at the start. `quiet_machine: false`.
- Concurrency never above 4 jobs (`JOBS`, capped in `common.py`). Work files live in `/work/cc2027-eval/` in the container.

## How to run

The archive is not mounted in the container. `run.sh` copies `scripts/` into the container, runs one script there, and copies
`results/<pin>/` back (Git Bash on Windows; `PIN=<id> JOBS=<n>` from the environment). One command per experiment:

| experiment | command | wall time of the dry run |
|---|---|---|
| S0 environment | `./run.sh e0_env.py` | seconds |
| E2 round trip, test corpus | `./run.sh e2_roundtrip.py --corpus test` then `./run.sh e2_classify.py` | 35 s + 20 s |
| E2 round trip, generator | `./run.sh e2_roundtrip.py --corpus progen --n 2000` (and `--features=-opover,... --tag _subset`) | 15 s each |
| E3 lines and complexity | `./run.sh e3_loc.py` (needs `venv-lizard`, see below) | seconds |
| E3 Camel vs native stages | `./run.sh e3_stages.py --corpus opt`, `./run.sh e3_stages.py --corpus all --stride 4` | 2 min, 20 min |
| E6 export + ONNX Runtime | `./run.sh e6_export.py` | 10 min |
| E9 differential testing | `./run.sh e9_difftest.py run --n 160`, then `analyze`, then `reduce` | 20 min, seconds, 6 min |
| E10 phases | `./run.sh e10_phases.py --corpus test --rounds 1` | 5 min |
| findings | `./run.sh repro_checks.py`, `./run.sh verify_defects.py`, `python scripts/write_defects.py`, `python scripts/summarize.py` | minutes |

For the final campaign: set `PIN` to the new pin (and `SRC` to its source tree), run the same commands; E9 with `--n 500` or more takes
about 7.5 s of 4-job wall time per program (62 min for 500). `lizard` is installed with
`python3 -m venv /work/cc2027-eval/venv-lizard && /work/cc2027-eval/venv-lizard/bin/pip install lizard`.

## What each script measures

- `common.py`: paths, the capped parallel map, `check_iso` (the isomorphism check in three levels, below).
- `run_checker.py`: runs the unmodified `test/tools/cml_roundtrip.py` with a larger recursion limit. `--fix-decl` patches in memory
  the one line that makes the shipped checker reject any document with a named declaration (defects.md B1); `--mask-codes` ignores
  the allocation-dependent `code` of opaque types (B2). `check_iso` reports the shipped verdict first; a verdict that needs a
  patch is named (`equal_after_decl_fix`, `equal_after_code_mask`) and never merged into `equal` silently.
- `e2_roundtrip.py`: `std::cml` on every program, recompile, compare. One outcome per case: `printed_equal`,
  `printed_unequal`, `refused` (with the refusal name and reason), `budget`, `crash`, plus `no_compile` (the original does not compile:
  the deliberate diagnostic cases), `printed_empty` (a module without a function), `recompile_fail` (the printed source does not
  compile), `checker_error`, `other_error`. `e2_classify.py` runs original and printed source of every unequal case and compares
  stdout and exit status (`behaviour_differs` is a printer defect for certain; `behaviour_same` needs review as printer defect or language gap).
- `e3_loc.py`: non-blank, non-comment lines with one counter for both languages (stage ranges are anchored in the source so a moved file fails loudly),
  decision points per function: lizard CCN for C++; for Camel `1 + #{if, for, while, case, &&, ||, ??}` in the body outside comments
  and strings (definition in the script header). Shared helpers are reported separately; `fold-branch-pruning` is the part of the native fold with no counterpart in the Camel fold.
- `e3_stages.py` + `e3_compare.mjs`: the Camel and the native stage on every program, two variants (`plain`, `after_inline`),
  per function with `test/tools/gir-dot.mjs#compareGirDotIsomorphic` and per program with `cml_roundtrip.py`; each difference is listed
  (`*_functions.jsonl`, with the node-label difference). Dumps over 8 MB are not compared and reported as `too_large`. No timing.
- `e6_export.py`: every `.cml` of `test/cases` and `examples` through `std::macro std::opt onnx::export`; outcomes exported /
  refused at a position / refused without a position / other; then ONNX Runtime against `std::nvm` on random inputs (seeded by file name),
  tolerance per element type (f32 abs 1e-5 + rel 1e-4, f64 1e-10 + 1e-9, integers exact). Forward pass only.
- `e9_difftest.py`: progen programs x 11 pipelines (none, `std::macro`, `std::macro` plus each of the first k stages of
  [devirtualize specialize inline fold cse algebra dce order], `std::macro std::opt`) x 4 interpreting back ends x 2 collectors
  (`--gc generational|mark-sweep`) + `std::cpp` (compiled with clang++ as `camel-cpp` does; no collector): 99 cells per program, each checked
  against `model.py`. `analyze` reports per program and per root cause and localises by the first bad pipeline on `std::nvm`; `reduce`
  reduces one representative per root cause with progen's reducer.
- `e10_phases.py`: `--time-phases` on every program (`std::macro std::opt std::gir`, which ends without running the program).
- `ddmin.py`: line-level reduction for crashes outside progen's domain. `repro_checks.py`, `verify_defects.py`, `write_defects.py`: re-run findings; `defects.md` is built from the files verify ran.
- `summarize.py`: writes `results/<pin>/summary.md`; every number in it is computed from a raw file.

## Results of the dry run (all numbers from `results/adb67e081/summary.md` and the raw files named there)

**E2 round trip** (`e2_*.jsonl`). Test corpus: 3,289 programs, 2,333 compile. `std::cml` refuses 1,828 (78.4% of the compiling),
prints 451; of the printed, 406 are isomorphic (90.0%) and 45 are not (36 with the same behaviour, 8 with different behaviour, 1 a
classifier artefact: both fail to compile); 13 printed sources do not compile, 2 crash, 39 programs print nothing (modules). Refusals by name: all 1,828 are
`CmlUnsupportedConstruct` (0 `CmlBigConstant`); the first construct met is an operator (728), a graph name that is not a source identifier (312), a named
type parameter (138), a type `std::cml` does not print (133), a tagged/nullable/cell tuple (102+), node attributes (57), a macro graph (41), a `dead` region (40), a closure capture (40);
224 refusals sit in a function of an imported library module. Generator programs, 2,000 seeds: 1,765 compile and **all 1,765 are refused**
(an operator on a named struct 1,482, a `dead` region 283); with a restricted feature set 1,657 compile and all are refused. So the generator half of E2
cannot be filled at this pin. The checker's budget was never exhausted (0 `budget`). `std::cml`'s own earlier scan (348 of 2,387 printed, 309 equal) is not directly comparable: the corpus has grown to 3,289 files.

**E3 lines and complexity** (`e3_loc.json`; Camel / native lines; max CCN):
cse 55 / 101 (7 / 27), dce 20 / 67 (8 / 14), fold 44 / 479 (3 / 36) plus 494 native lines of branch pruning with no Camel counterpart (max CCN 127), saturate 4 / 11 (the native
pass is a wrapper that runs the Camel pass). **Isomorphism** (`e3_opt*.jsonl`, `e3_all_stride4*.jsonl`): the optimisation corpus `test/cases/opt` (146 files, 145 compile), and a deterministic 1-in-4 sample
of `test/cases` (823 files, 576 compile; the full corpus was projected at over an hour and some Camel dumps are 449 MB). Share of functions isomorphic by the dot checker, variant `plain`
(opt corpus / sample): fold 88.6% / 92.0%, cse 96.8% / 96.6%, dce 98.3% / 99.6%, saturate 100% / 100%. Share of programs where both checkers (dot and canonical) agree they are equal: fold 67.4% / 66.1%, cse 71.6%* / 77.1%*,
dce 93.8% / 96.5%, saturate 100% / 99.8% (*of the programs on which the Camel stage runs; it fails on 36 of 145 and 143 of 576, A8). The dot checker compares degree signatures and is coarser than the canonical one: 28 (opt corpus, cse)
and 68 (sample, cse) program x variant cells are dot-isomorphic and canonically unequal. Every difference is listed per function in `*_functions.jsonl`; the kinds: fold, `BRCH`/`JOIN` pairs the native pass prunes and the Camel pass keeps (documented gap), constants of array type the native pass folds through `reshape`; cse, constants of float and
other types the Camel pass does not merge (documented); dce, `idx_arr` operations. Three Camel defects: A8 (cse fails), A9 (fold has no budget); and the checker defects B1, B2 changed the verdicts and are reported separately. Timing was skipped as specified.

**E6 export** (`e6_export.jsonl`, `e6_ort.jsonl`). 3,318 programs (3,088 declare `main`). Of the 2,271 that reach the exporter: 134 exported, 1,952 refused at a source position, **185 refused without a position, all files without a `main`; 0 among the files with a `main`**. 1,867 refusals are the impure `println` family. Besides: 957 do not compile, 52 other errors (11 internal errors of `onnx::export`, 8 of `std::opt`, A5), 27 compiler crashes (A6) and 11 time-outs (120 s).
ONNX Runtime against `std::nvm`, forward: of the 134 exported models, 53 agree (max abs error 2.4e-7), 51 are not comparable (the model's inputs are not `main`'s parameters: the program exports a function of its own), 29 native runs failed (21 without any message), 1 ONNX Runtime run failed (Gather out of bounds on random integer inputs), 0 disagree. Gradient models were not compared (not requested for the dry run).

**E9 differential testing** (`e9_cells.jsonl`, `e9_summary.json`, `e9_reduced.json`). 160 seeds (reduced from the 500 asked: the pilot of 12 programs took 153 s, the full run of 160 took 1,190 s; 500 would take about an hour). 22 programs (13.8%) are rejected by the compiler on the first cell (generator disagrees with the compiler); 138 ran in 99 cells each (13,662 cells): 12,138 OK, 1,208 legal located refusals, **0 wrong values**, 42 crashes, 112 refusals of a pass without a source position (all `PassInternalError`), 14 errors without a diagnostic, 148 not run (after 6 crashes). **10 of 138 programs (7.2%) fail**, in 6 root causes (3+3+1+1+1+1 programs): `std::opt` crash (3), crash of `std::fvm`/`std::jit`/`std::prl` after an optimised pipeline (3+1), `PassInternalError` in `std::opt`, `std::opt::inline` and `std::opt::fold` (1 each). Every cell failure of the 10 programs is a crash or an internal error. A6 note: `std::cpp` is refused after any call-rewriting pass for about 55% of programs, so cpp coverage is nearly limited to the first two pipelines. Minimal programs: defects.md A4.

**E10 phases, DRY RUN** (`e10_phases.jsonl`, `e10_summary.json`). 3,289 programs, 1 round, 2,266 ran (`std::macro std::opt std::gir`); median total 252 ms; the median wall time of the `pass` phases is 211 ms, `library` (loading `prelude` and imported modules) 74 ms, `gct` 72 ms. Not interleaved, shared machine, one round: not for the paper.

**Not done**: E1 (design note below), E4, E5 (wait for the next pin), E7 (needs a test hook), E8. The E9 generator-coverage histograms (node kinds, region nesting depth) and the Camel-stage timing of E3/E10 were not produced. E9 pipelines are the prefixes of one round of `std::opt` (each pass standalone), not of the Camel stages.

## E1 design note (not built)

Goal: for every row of `tab-construct`, a checker asserts the construct's image on every test program that contains the construct; the cell is (programs whose image checks) / (programs containing the construct).

- **Input**: `std::jgir canonical=true` (version 2: graphs, nodes with kind and inputs by kind and slot, control regions with kind/parent/owner/index/ports/result, types) -- the document `cml_roundtrip.py` reads, so its loader can be shared. Never the DOT dump. Run with no pass: the image is the front end's.
- **Which programs contain a construct**: found syntactically from the parse tree (`camel f.cml --inspect --ast` or `camel-parsecheck`), one detector per row (`if`/`match`/`??`/`!!`/`&&`/`||`, `loop`/`for`/`while`, `sync`, `var`, lambdas and `f<w>`, calls). The detector must not look at the graph, otherwise a construct that vanished from the graph would also vanish from the denominator.
- **One predicate per row** over the document: operator call = an `OPER` (or `CAST`/`ACCS`/`FILL`) whose data inputs come from the argument nodes in order; function = one graph, `PORT` nodes equal the parameters in number, kind and order; known call = `FUNC` naming the callee graph; function-value call = `CALL` with the callee as an input; `f<w>`/closure = `BIND` of function type with the `with` inputs; branches = one `BRCH` with one Arm region per arm, each owned by it, results as its ports; loops = one `LOOP` with LoopCond and LoopBody regions and state ports; `sync` block = sync edges in written order between statements with an effect or a possible fault and to the block value, and none elsewhere; effects on one resource and writes to an escaping `var` = order edges in written order, which never carry a demand; non-escaping `var` = no node, one version per write; module top level = nodes of the root graph.
- **Constant folding by the front end** removes some constructs from the graph (`2 * 3`, a constant condition). The checker states the exemptions as rules and counts the programs they exempt in a separate column; it must never turn them into passes.
- **Failure output**: construct, program, expected image, image found (node ids and kinds). **Negative tests** for the checker itself: mutate each image in a copy of the document (E7's operators can be reused) and require the predicate to fail, otherwise a vacuous predicate would pass.

## What the final campaign still needs

1. A quiet machine and interleaved rounds for E3/E10 timings (not measured here), 10 rounds, bootstrap CIs.
2. E9: `--n` 500 or more (about an hour per 500); an extension of the pipeline list to the Camel stages (`opt::fold`, `opt::cse`, `opt::dce`) once A8 and A9 are fixed; gradient pipelines after the E5 pin; the coverage histograms; a decision on `std::cpp` (A4 note) and on the generator drift (defects.md C).
3. E2: the generator half is empty until `std::cml` prints operators on named types, `dead` regions and closures; the report should then list gaps (language) apart from defects (printer); A7 gives the defects found.
4. E3: fix B1/B2 in the tools (the numbers above use patched verdicts), run the full corpus rather than a 1-in-4 sample (needs a cap on the dump size, A9), add the per-function canonical comparison.
5. E6: a policy for "exportable main" (the denominator), input binding for models exported by `export_model` inside a program, struct parameters, and the gradient comparison.
6. E1, E4, E5, E7, E8 as in the plan; E7 needs the test hook.
7. Re-run every experiment on the second pin. The defects above went to the development side on 2026-11-01. Two
   executor faults found the same day may change E9 results: the execution plan schedules all region members, and
   liveness walks back along control edges. The second pin states their status.
8. Callee rewrites are lost at run time (ECOOP closure probes, `ECOOP2027/artifacts/closure-probes/NOTES.md` M2,
   p10c4; seen on adb67e081, fb1f6213b and later builds). After `user->rewrite<[drop_one]>`, `graph_of` shows the callee
   `target` rewritten, but calling the result still runs the original `target`. Any stage that edits the graphs a
   function reaches (`graphs_of`) is affected the same way if the executor keeps the old callee: for E9 a stage that
   is wrong only in a callee would run the original callee and agree with the reference, so the prefix would not be
   named; for E3 the graphs agree while the runs do not test the callees; for the "simplify" case the printed
   counts and the run disagree. On the second pin, re-run p10c4 first; if M2 is still open, restrict E9 programs
   whose stages touch callees or report them separately, and keep callee rewrites out of the paper's examples.
9. E7 (mutation study of commit validation) is the experiment the research-paper version rests on: inject faults
   into existing stages systematically, count how many commit refuses, whether the diagnostic names the faulty stage,
   and how many reach a back end. It has no data yet and needs the test hook.
