# Process-trace audit of `gh/integration` (193e81d38), public scope

Read-only. Source: `git grep` / `git ls-tree` on `gh/integration`, `internal/` excluded.
Full per-line listings of each family (path:line:text, cut at 200 chars) are in the scratchpad directory next to this report:
`rq.txt` (397 lines), `e.txt` (270, test/cases, src/stdlib, docs/technical already removed), `w.txt` (78), `h.txt` (51), `n.txt` (62), `c.txt` (293, mostly domain), `files.txt` (all 8708 public paths).
Each is reproducible with `git grep -nIE '<pattern>' gh/integration -- src test benchmarks scripts showcase docs docsgen cmake examples packaging promo agents`.

## 0. The checker's own blind spots (this explains why all of the below is still in)

`scripts/check-process-traces.mjs` reads only `src/`, `scripts/`, `internal/tools/`, `test/`, and only these extensions: `.cpp .h .hpp .cc .c .inc .def .cml .cmake .mjs .js .ps1 .sh .toml .txt`.
- Not read at all: `benchmarks/`, `docs/`, `docsgen/`, `showcase/`, `cmake/`, `examples/`, `promo/`, `packaging/`, `agents/`, `.github/`.
- Not read even inside the four trees: `.md`, `.json`, `.py`, `.csv`, `.tsv`, `.rs`-like others, i.e. all Python drivers (`test/tools/e9diff/e9diff.py`, `test/tools/faultshapes/inject.py`, ...), all READMEs, `test/selection/*.json`, `test/plan-selection.json`, baselines.
- No pattern for any paper code (RQn, En, Wn, Nn, Hn, Cn, Sn, An), for `internal/collab/`, for `Camel-Archive`, `CC2027/ECOOP2027/ICPC2027`, `Kogler7/`, for a hex hash used as a directory name or in a record file name, nor for a `D:\Temp\...` default path.
- Measured size of what the existing patterns (dates, `D-/C-yyyy-n`, roles, `internal/`, host names) would hit in the unscanned trees: dates 760 lines in `docs/`, 414 `docsgen/`, 54 `benchmarks/`, 25 `showcase/`, 21 `examples/`, 62 `agents/`; `D-/C-yyyy-n` 34 in `benchmarks/`, 5 `docs/`, 3 `docsgen/`; Chinese role names (负责人|决策者|协调者) 382 in `docs/`, 10 each in `benchmarks/`, `test/`; `internal/` pointers 106 in `docs/`, 39 `benchmarks/`; `88zjwei`/`/home/zjwei`/`D:\Temp\...`/`D:\Projects\Camel-wt\...` 20 in `docs/design/*/plan*.cn.md`, 20 `benchmarks/`.

## 1. Summary table

| family | where | lines (approx.) | verdict |
|---|---|---|---|
| `RQ1/RQ2/RQ3` + dirs `benchmarks/rq1`, `rq2`, `rq3` (101 paths), test names `benchmarks.rq1.*`, `benchmarks.rq3.*`, plan `perf/rq2_c1`, tag `rq2`, `h2` | benchmarks, test, scripts, docsgen, src comment | ~400 (324 excluding generated tables) | REAL |
| env var `CAMEL_RQ2_{DATA,OUT,STAGE,STEPS,LR,EXPORT}`, output prefix `CAMEL_RQ2 `, log prefix `[rq2]` | `benchmarks/rq2/*` | 70 | REAL (runtime-visible) |
| matrix entry ids `a1..a4,b1..b4,c0..c4` as file names, `expected/<id>-{check,bench}.txt`, `programs.tsv` id column, README table, `run_cell.* a1 fvm 1 bench`, smoke test names `a1_fib` | `benchmarks/rq1/matrix/**` (44 paths) | ~120 | REAL (labels of the paper's table rows) |
| `benchmarks/cc/hot/a1_*..a5_*` (`A-class`), `q_a1..q_f` probes | `benchmarks/cc/hot`, `benchmarks/cc/probes` | ~30 | REAL, lower confidence |
| `E1`..`E17` experiment numbers, `E<n>/T<m>` ids, `E5-W1`, dirs `benchmarks/e3_*, e5_rerun, e8_*, e8-commit, e10_*, e12tvm, e13, e14dyn, e15continual, e16gpu, e17attr`, `test/tools/e9diff/`, `test/plans/feat/opt/e9.plan.toml`, `scripts/check-e9-full.mjs`, output `[E9]`, `E8-COST`, `E8-DIFF`, `E8-A/B`, env `CAMEL_E5_OUT`, `CAMEL_H9_VALUE`, `E16_BUNDLE` | benchmarks, test, scripts, docs/design | ~300 | REAL |
| `W1..W11` (`benchmarks/w10/`, `docsgen/w10-throughput/`, `W10-RUN`/`W10-ROUTE` output lines, `benchmarks/cc/paper-data/w8-*, w9-*, w10-*`, `W1/W2/W5/W7/W8` in `src/compile` and `test/` comments) | many | ~70 | REAL (except `W0/W1` as weight matrices and Philox constants: false positive) |
| `N1..N7` namespace-rule item labels (`test/plans/feat/compile/namespace_rules.plan.toml`, `src/compile/src/gir/names.cpp`, `builder.h`, 4 `.cml` headers, `docs/design/graph-model/README.cn.md`); `N4`/`N3` in `test/cases/probe/n4-chain`, `test/plans/feat/probe/n4-chain`, `test/tools/h4-n3-driver.mjs` | | ~50 | REAL in test/src (design-doc item numbers); inside `docs/design/graph-model` it is the doc's own numbering (acceptable there) |
| `H<n>` work-item/hypothesis numbers (`H17`, `H21`, `H51`, `H123`, `H160`, `H203`, `H221`, `H2` row, `H3`, `H4`, `H9`, `AD/H1`) | `docs/design-principles-log.cn.md` (22), `benchmarks/rq2`, `test/plans/perf/rq2_c1`, `src/kernel/core/derivative.*`, `test/perf-baseline.json`, `showcase/c3/WALLS`, `test/tools/h4-n3-driver.mjs`, `CAMEL_H9_VALUE` | ~50 | REAL; `promo/logo/design.py` `H1..H3` (points of a drawing) and `Merge H160` fixture in docs_ai_reference are FALSE/fixture |
| `C0..C3` configuration labels of the RQ2 ablation | `benchmarks/rq2/*`, `benchmarks/README.md:553-571`, `test/plans/perf/rq2_c1.plan.toml`, `benchmarks/cc/paper-data/reread-*` | ~120 | REAL |
| `C1..C3` cause labels of a defect campaign | `test/cases/opt/progen/README.md:24,387-468`, `F06..F34` ids | ~25 | REAL (private ledger numbering; also holds `lane/frontend-fixes`, `lane/simplify-fixes`, hash `ff52c85b`) |
| `C1..C6, D4, D5, I2, S1` showcase ids | dirs `showcase/c1-linear-logistic, c2-mlp-mnist, c3-char-transformer, c6-vae, d4-mcts, d5-tree-lstm, i2-diffusion-step, s1-stream-fib`; `test/plans/perf/showcase_{c1,c2,c3,c6,d4,d5}.plan.toml`, `showcase_{d4,i2,s1}.plan.toml`; `scripts/perf-gate.mjs:293-312`; `test/plans/perf/training_steps.plan.toml` "the C2 step" | ~140 | PROBABLE (numbering of the showcase plan in `docs/design/showcase`); a numbered prefix is meaningless to a reader. Lower confidence than RQ/E. |
| `S0..S10` slice labels of design plans | `docs/design/gpu/plan*.cn.md`, `docs/design/graph-store/plan*.cn.md`, `docs/design/rewrite/plan-verification.cn.md`, `src/stdlib/tiles/*` | ~90 | REAL only as "step N of a plan" in docs/design plan pages (those pages are dispatch plans: dated rulings, roles, hosts, worktree paths). FALSE: `S3-opt-hang` is an archive path, `S5.5` see §3. |
| `A1..A7` defect/step labels | `docs/design/graph-store/plan-roundtrip.cn.md`, `docs/design/io-concurrency-streams/plan.cn.md`, `test/plans/feat/compile/transforms.plan.toml:1807`, `nullable_assign.plan.toml:24` | ~20 | REAL (defect-list item numbers). FALSE: `A1 B A2` interleave in ab.py; `A1..A4` in `benchmarks/diy/route_a_jax.py` are steps of that script (domain, but see E7); `A1|A2` in `linear/sync_order.plan.toml` are program output tokens |
| `paper S5.5`, `§A.4`, `§A.5`, "MLSys 2027 eval", "eval plan", "CC paper's E9", "ECOOP measurement plan (2026-11-18)", `CC2027`, `ECOOP 2027 sec. 6`, `ICPC2027`, `Camel-Archive`, `Kogler7/Camel-Archive` | benchmarks (~70), test (~38), docs (28), examples (6) | ~150 | REAL |
| `prelim`, `prelim-not-quiet`, `Mode prelim\|formal` | `benchmarks/cc/paper-data/mlp-cpu-wall-runner.ps1:61-307`, `paper-data.mjs:745-747` (path `internal/reports/cc-eval-prelim/2026-11-28/...`), `reread-manifest.json:446,528`, `test/tools/faultshapes/inject.py:13,39,78` (`internal/reports/cc-prelim/...`) | 25 | REAL in the two `internal/reports/...` pointers; the mode name `prelim`/`formal` is a measurement mode (domain-ish) but the status string `prelim-not-quiet` is a project label |
| directory names `benchmarks/cc/`, `benchmarks/cc/paper-data/`, `benchmarks/cc/perf-w/`, `reread-plan.cn.md`, `reread-manifest.json`, `records/e3-summary-29ea0a011.md` | | 85 paths | REAL (named for the paper, a reread schedule, and a commit) |
| hash as a path component `test/cases/opt/adb67e081/` and prose "result adb67e081" | test/cases, `test/plans/feat/compile/fold_arms.plan.toml` (7), `test/plans/feat/opt/e9.plan.toml` (6), `docs/technical/60_...`, `src/kernel/runtime/draft_inline.cpp`, `benchmarks/cc/paper-data/e3_loc.py` | 25 | REAL |
| `internal/collab/...` and `internal/reports/...` pointers from code | `src/compile/src/gir/builder_resources.cpp:798`, `src/kernel/facts/facts.cpp:1344`, `test/tools/faultshapes/inject.py`, `benchmarks/cc/paper-data/paper-data.mjs:745-747`, docs/ (106) | 12 outside docs | REAL (`tiles/internal/*.h` is a normal C++ directory: FALSE, 90 of the 102 `src/` hits) |
| `D-<yyyy>-<n>` / `C-<yyyy>-<n>` in unscanned trees | benchmarks/cc/hot, paper-data, rq1 READMEs, `docs/`, `docsgen/` | 42 | REAL (checker pattern exists, tree is not read) |
| Absolute host paths `D:\Temp\...`, `D:\Projects\Camel-wt\...`, `/home/zjwei/...`, host `88zjwei` as defaults or instructions | `benchmarks/cc/paper-data/*.ps1`, `benchmarks/cc/perf-w/alloc-sites-diff.py:14-15`, `benchmarks/rq1/matrix/run_cell.ps1:27`, `docs/design/**/plan*.cn.md` | ~40 | REAL |
| Spec-section pointers `... §3`, `§5.04 item 3`, `core abstractions §6` | src, test | ~35 | FALSE if the target page is in `docs/`; REAL where it cites `generic-rule-instantiation-set-and-predicate` etc. (names of pages that are not in the public tree) with a ruling date: `test/cases/modules/rules/*.cml` (8 files) |
| `D1..D3` | `docs/design/graph-model/README.cn.md:1903-1905` (defect table of that page) | 3 | page-local numbering, acceptable |
| `N` size, `W` weights, `H` hidden, `E` exponent, `C1` variable, `a1` variable, `S3/S4` in table of hashes, `N1` in `{2:N1}` format spec and in `docs/design/gpu/plan.cn.md` graph node names `N1..N3`, `A1 B A2`, `E`,`E2`,`E3` string fixtures in `tensor.plan.toml:1246`, `promo/logo/*` | | most of the 283 `E<n>`, 293 `C[0-3]`, 78 `W<n>` hits | FALSE POSITIVE |

## 2. Real-trace families, occurrences

(Listing is exhaustive by path for names; for line content I give every distinct location in non-data files and the count for bulk files. Complete line text is in the scratchpad files above.)

### 2.1 RQ labels

Directory and file names (all of `benchmarks/rq1/**` 64 files, `benchmarks/rq2/**` 6, `benchmarks/rq3/**` 30):
- `benchmarks/rq1/README.cn.md`, `readings.plan.toml`, `binary-trees/`, `fannkuch-redux/`, `mandelbrot/` (+`reference/ref-mandelbrot-500.pbm`, `ref-mb-8.pbm`), `nbody/`, `spectral-norm/`, `crosslang/{README.md,compare.mjs,manifest.toml,versions.mjs}`, `tools/{compare_mandelbrot.py,rq1_readings.mjs}`, `matrix/**` (44 paths).
- `benchmarks/rq2/{ablation.py,c1_jit_invoke.py,four_stage.cml,four_stage_check.py,make_data.py,matrix.csv}`.
- `benchmarks/rq3/autodiff/**` (16), `benchmarks/rq3/capture/**` (14).
- `test/plans/perf/rq2_c1.plan.toml` (id `perf.rq2_c1_jit_invoke`, tags `"rq2","h2"`).
- test entry names: `benchmarks.rq1.{a1_fib,a2_binary_trees,a3_queens,a4_permute,b1_mandelbrot,b2_nbody,b3_spectral_norm,b4_sieve,c0_markov_chain,c1_monte_carlo,c2_mandelbrot_rows,c4_pfib,fannkuch_redux}`, `benchmarks.rq3.{rnn_varlen,adaptive_ode,early_stop_train,rnn_residual,helper_call_in_recursion,local_tensor_literal_argument,loop_output_times_weight,nested_if_recursion,or_in_stop_condition,tuple_state_while_loop}` (74 lines in `test/plans/feat/benchmarks/smoke.plan.toml`), plan id `rq1.readings`.
- generated/tracked tables that carry the paths: `test/plans/feat/parse/golden/ast_hashes.txt` (32 lines, `.cml` under rq1/rq2/rq3), `test/selection/coverage-table.json` (25), `test/selection/moved-entries.json:1403-1422` (the `benchmarks.rq3.*` move records), `test/plan-selection.json:841-842`.

Prose/comment/line occurrences outside those files:
- `benchmarks/README.md:544` `## RQ2 ablation (local rewriting)`, `:546-550,553-571`.
- `benchmarks/classic/README.md:1` `# RQ1 classic suite`; `benchmarks/classic/{binary_trees,fannkuch,mandelbrot,nbody,spectral_norm}/main.{cml,cpp}:1` `// RQ1 classic suite[, C++ column]: ...` (10 files, line 1 each).
- `benchmarks/cc/hot/README.md:1` `Hot-function optimisation probe (RQ2 evidence)`.
- `benchmarks/baselines/run_all.py:18`, `torch_compile_runner.py:11`: `results/rq4_train.csv`.
- `benchmarks/rq3/capture/lang/{mingpt_generate,fairseq_beam}.cml` ("the RQ3 capture column's ..."), `lang_column.mjs:4`, `test/plans/feat/capture/lang_column.plan.toml:5`.
- `benchmarks/rq1/crosslang/README.md:1,3,64,98`, `manifest.toml:1,36-37`.
- `benchmarks/rq1/*/README.cn.md:1` "（RQ1 用）" title suffix, 5 files; `benchmarks/rq1/matrix/README.md:1,104`; `reference.py:5`; `run_cell.ps1:1`.
- `benchmarks/cc/paper-data/{paper-data.mjs:38,39,66,76,77,311,429; check-headers.mjs:95; README.md:65,136,137; crosslang-timing.mjs:6; w8-field-equality.mjs:48}` ("the runtime-cost paragraph of RQ1", "every RQ1 program", "the RQ2 ablation").
- `benchmarks/rq2/{four_stage.cml:2 "RQ2 H2 --", four_stage_check.py:4, c1_jit_invoke.py:4, ablation.py:5 'section "RQ2 ablation"', make_data.py:4}`; `test/plans/perf/rq2_c1.plan.toml:6`.
- src: `src/stdlib/std/gir/json/gir_canonical.cpp:343` comment names `benchmarks/rq1/binary-trees` (path, becomes stale on rename).

Env vars / output:
- `CAMEL_RQ2_DATA`, `CAMEL_RQ2_OUT`, `CAMEL_RQ2_STAGE`, `CAMEL_RQ2_STEPS`, `CAMEL_RQ2_LR`, `CAMEL_RQ2_EXPORT` (`four_stage.cml:25-26,47-55,134,149,194-195`; `four_stage_check.py:76-79,122,153,204,224`; `c1_jit_invoke.py:174,340,355`), prefix `startswith("CAMEL_RQ2")` at `four_stage_check.py:88,100`, `c1_jit_invoke.py:174`.
- Output prefix `CAMEL_RQ2 <section> <key>=<value>` printed by `four_stage.cml:91-175` (14 `println` sites), parsed by `four_stage_check.py:97-100`.
- Log prefix `[rq2]` in `make_data.py:101`, `four_stage_check.py:248,293-297`, `c1_jit_invoke.py:357`.
- Data directory default `benchmarks/artifacts/rq2` (`four_stage.cml:26,47`, `make_data.py:9-15,39`).

### 2.2 Matrix entry ids
Files: `benchmarks/rq1/matrix/{a1_fib,a3_queens,a4_permute,b1_mandelbrot,b4_sieve,c1_monte_carlo,c2_mandelbrot_rows,c4_pfib}.cml`, `expected/{a1,a2,a3,a4,b1,b2,b3,b4,c0,c1,c2,c4}-{check,bench}.txt` (24 files), `programs.tsv` column `id`, `matrix-check.csv`, `matrix.sh`, `run_cell.sh|ps1`, `README.md` table (`A1`..`C4`, lines 10-19,148-151,178-179), `reference.py`.
Note id gaps (`a2` and `b2/b3`, `c0` live in other dirs; no `c3`): the ids are table-row labels, not names.
References by id: `benchmarks/cc/paper-data/paper-data.mjs:207,227,400,401` (`C3`, `C0 to C4`), `size-sweep.mjs:125-137`, `cpp-three-part.mjs:37,50,84`, `startup-reading.mjs:52,82`, `reread-manifest.json:99,112-125,274`, `benchmarks/cc/hot/*` (`a1_fib_*`, `a3_*`, `a4_*`, `a5_*` copies of the same ids), `benchmarks/cc/paper-data/startup-timed-main.cml:6,22`, `test/cases/opt/analysis/hot_profile_file.cml:1`, `test/plans/feat/opt/analysis.plan.toml:41,47,50,51,60` (`hot_only.*`), `docsgen/backend-speed-readings/README.cn.md:44,67,126`.

### 2.3 E-series (experiment numbers of the earlier MLSys eval and the CC campaign)
Directories/files: `benchmarks/e3_portability.py`, `e3_torch_gpu_context.py`, `e5_rerun.py`, `e8_cold_start.py`, `e8-commit/{gen_e8_commit.mjs,run_e8_commit.ps1}`, `e10_first.cml`, `e10_second.cml`, `e10_wrap.cml`, `e10_wrap2.cml`, `e12tvm/**` (5), `e13/**` (11, incl. `l2a..l2d`, `l2x*` probes), `e14dyn/**` (3), `e15continual/**` (3), `e16gpu/**` (6, incl. `t12a..t12e`), `e17attr/**` (8), `benchmarks/d13_train_eval.py`, `benchmarks/lora/e9_*.{py,cml}`, `benchmarks/cc/paper-data/{e3-recount.py,e3_loc.py,e8-commit-gen.mjs,e8-commit-diff.mjs,e8-commit-cost.mjs}`, `test/tools/e9diff/{README.md,baseline.json,e9diff.py}` (e9diff.py: 55 hits), `test/plans/feat/opt/e9.plan.toml`, `scripts/check-e9-full.mjs`, `benchmarks/diy/route_{a_jax,b_torch,c_tf1}.py` ("E7 route A/B/C"), `benchmarks/baselines/*` ("E2 training-step benchmark", 4 files), `benchmarks/finetune/*` ("E1", 8 files), `benchmarks/common/{models.py:125,219,229; reference_numpy.py:148,154,163; loadmon.py:4}` ("E5 measurement protocol (MLSys 2027 eval)", "E6 scale probe"), `benchmarks/{resnet,resnetbn,transformer4,transformer_big,gru_big,lenet_big,mlp_big}/*` ("E6", "E5-W1 upscaled").
Test-visible: `test/plans/feat/modules/onnx.plan.toml:594,620,650,677,728,762,787,952` desc prefixes `E13/T5:`, `E14/T7:`; `test/plans/feat/opt/e9.plan.toml:5,7` "E9 differential campaign (A4b-A4e, pin adb67e081 ...)"; `test/plans/feat/{opt/commit_refusal.plan.toml:100,opt/progen.plan.toml:23,trans/cpp.plan.toml:785,compile/var.plan.toml:759}`; `test/tools/cppexec/{expect.txt:375,expect_specialize.txt:20}`; `test/passes/test/include/camel/passes/test/commit_checks.h:6,13`; `src/stdlib/std/cpp/function_emitter.cpp`; `test/cases/compile/var/loop_state_starts_from_the_last_write.cml`, `test/cases/opt/inline/loop_wait_after_inline.cml`; `scripts/plan-inventory.mjs:647`.
Runtime-visible output/env: `[E9] wrong N refused N crashed N` and friends (`e9diff.py:519-546`, parsed by `scripts/check-e9-full.mjs:120-139`), `E8-COST`, `E8-DIFF`, `E8-A`/`E8-B` (`kit-smoke.plan.toml:10-15,54`, `e8-commit-*.mjs`), `E16_BUNDLE` (`benchmarks/e16gpu/gpuenv.py:15`), `CAMEL_E5_OUT` (4), `CAMEL_H9_VALUE` (2, found under src/test/benchmarks; check where used), pipeline id `E1` (`benchmarks/pipeline/pipelines.py:15,78`, `run.py:49`, `selftest.py:275`: here `E1` is a pipeline id of the pipeline matrix, i.e. a label inside the tool's own domain, but it collides with the experiment name; rename with the rest).
Docs: `docs/design/effects/analysis.cn.md:86,88` ("ECOOP 证明方的结论", "CC 稿 3.4 与 E8 引用"), `docs/design/graph-editing/README.cn.md:188`.

### 2.4 W-series
Names: `benchmarks/w10/{README.md,gen_w10.mjs,run_w10.ps1,summarize_w10.ps1}`, `docsgen/w10-throughput/**` (7; includes `reading-2026-11-30.cn.md`, dated, and `w10-throughput-raw.csv` with 360 date lines), `benchmarks/cc/paper-data/{w8-field-equality.{mjs,csv},w9-module-operators.{mjs,csv},w10-gt10k.mjs,w10-gt10k-chain.csv}`.
Output/runtime: `W10-RUN`, `W10-ROUTE run|saturate|view|edit` printed by the generated program (`gen_w10.mjs:26,81-105`), parsed by `run_w10.ps1:104,109`.
Comments: `src/compile/src/gir/builder.h:3245` (W8), `builder_control.cpp:2790` (W8), `test/passes/test/each.cpp:200` (W5), `test/plans/feat/compile/ref.plan.toml:892` (W1), `consistency/comprehension.plan.toml:31` (W2), `opt/each_find_value_slot.plan.toml:1,23` (W7/W8), `opt/commit_refusal.plan.toml:441,446` (W1); `docsgen/line-count-discipline/README.cn.md:92` (W9-1), `docsgen/w10-throughput/README.cn.md:3,76` ("工作站静窗口（W4）"), `docs/design-principles-log.cn.md`.

### 2.5 N-series, H-series, others
- N: `test/plans/feat/compile/namespace_rules.plan.toml:45-299` (16 desc strings starting `Row k (Nn):` / `Nn:`), `test/cases/compile/namespace_rules/p28_ns_values_export.cml:1`, `p29_using_block.cml:2`, `p31_import_one.cml:1`, `p32_layers.cml:1`, `src/compile/src/gir/names.cpp:89,300`, `builder.h:343`, `test/cases/probe/n4-chain/n4_accept_chain.cml:5`, `test/plans/feat/probe/n4-chain/n4_accept_chain.plan.toml:1,6`, `test/tools/h4-n3-driver.mjs:1,90`.
- H: `src/kernel/core/derivative.cpp:58`, `src/kernel/include/camel/core/derivative.h:290,298` (`(C24, AD/H1)`), `test/plans/feat/mm/process_state.plan.toml:49`, `test/perf-baseline.json:43` (`Merge H160`), `test/plans/perf/rq2_c1.plan.toml:4,6,35`, `showcase/c3-char-transformer/WALLS.cn.md:310,336`, `docs/roadmap.cn.md:95`, `docs/design-principles-log.cn.md:678-832` (22), `benchmarks/cc/paper-data/reread-{plan,manifest}`.
- Cause/defect ids: `test/cases/opt/progen/README.md` (`F06..F34`, `C1..C3`, `lane/frontend-fixes`, `lane/simplify-fixes`, hash `ff52c85b`, "since A-C").
- A: `test/plans/feat/compile/transforms.plan.toml:1807`, `nullable_assign.plan.toml:24`, `docs/technical/18_sync_control_semantics.md:129` ("跟踪项见 OWNER-QUESTIONS 的 A1、A3–A6、A9"), `docs/design/graph-store/plan-roundtrip.cn.md:186-693`.
- Paper section cites: `benchmarks/e17attr/{account_flops.py:30,assemble_attribution.py:271}` ("paper S5.5"), `benchmarks/e3_portability.py:4` (§A.4), `e3_torch_gpu_context.py`, `e5_rerun.py:4,573` (§A.5, "eval plan §A.5"), `test/plans/feat/examples.plan.toml:256` ("ECOOP 2027 sec. 6"), `src/kernel/include/camel/runtime/canonical.h:33` ("the ECOOP specification's 6.4"), `test/tools/e9diff/README.md:3`, `test/cases/opt/writings/{effect_parallel_clock.py:1, fx_greedy_fusion.py:5,19,117, greedy_fuse.cml.in:4, greedy_fusion_writings.py:1,97,228}`, `test/plans/feat/opt/writings.plan.toml:1,61,78`, `test/cases/opt/adb67e081/README.md:1,3` (path `CC2027/eval/results/adb67e081/e9_reduced/` in `Camel-Archive`), `test/plans/feat/compile/fold_arms.plan.toml:39`, `test/cases/opt/generic/hang_branch_00017.cml:2-3`, `test/plans/feat/opt/generic.plan.toml:2096` (`Kogler7/Camel-Archive`, `ICPC2027/study/...`), `test/conformance/README.md:101` (`Camel-Archive/ECOOP2027/study/...`), `scripts/check-doc-links.mjs:649,657`, `scripts/check-references.mjs:145` (these two list the external trees on purpose; they are tooling and may stay, but name the trees generically).
- `benchmarks/pipeline/*` label `"preliminary, container on a dev machine"` (`classify.py:142`, `compare_runs.py:28`, `corpus.py:441`, `deviations.py:33`, `exclusions.json:2`, `run.py:634`, `x1a.sh:28,44`): it is data in output rows; describes a condition rather than a project step. Soft.

## 3. Proposed replacements

Principle: name by what is measured/what the program does; the paper maps its own labels to paths in its own repository.

### 3.1 Directories
| now | proposed | notes |
|---|---|---|
| `benchmarks/rq1/` | `benchmarks/backends/` (programs, matrix and cross-language references that every back end runs and compares) | RQ1 is "does every back end give the same answer and what does it cost" |
| `benchmarks/rq1/{binary-trees,fannkuch-redux,mandelbrot,nbody,spectral-norm}` | `benchmarks/backends/clbg/<name>/` (they are CLBG ports) | |
| `benchmarks/rq1/crosslang` | `benchmarks/backends/crosslang` | keep |
| `benchmarks/rq1/matrix` | `benchmarks/backends/matrix` | keep word "matrix" (a program x back end table) |
| `benchmarks/rq1/tools/rq1_readings.mjs` | `benchmarks/backends/tools/clbg_readings.mjs` | |
| `benchmarks/rq1/readings.plan.toml`, id `rq1.readings` | `benchmarks/backends/readings.plan.toml`, id `backends.clbg_readings` | |
| `benchmarks/rq2/` | `benchmarks/local-rewrite/` (ablation of the pipeline configurations on the four-section training program) | |
| `benchmarks/rq2/four_stage.cml` | `training_sections.cml` | "stage" is also overloaded with pipeline stage |
| `benchmarks/rq2/c1_jit_invoke.py`, `test/plans/perf/rq2_c1.plan.toml` (`perf.rq2_c1_jit_invoke`, tags `rq2`,`h2`) | `benchmarks/local-rewrite/jit_invoke.py`, `test/plans/perf/jit_invoke_sections.plan.toml` (`perf.jit_invoke_sections`), tags `jit`, `ablation` | |
| `benchmarks/rq2/matrix.csv` | `ablation.csv` | |
| `benchmarks/rq3/autodiff`, `capture` | `benchmarks/transform-libraries/autodiff`, `.../capture` (programs that the library derivatives and the capture column run) | |
| `benchmarks/classic/` | keep dir; fix the `RQ1 classic suite` header to `Classic suite` | |
| `benchmarks/cc/` | `benchmarks/readings/` | CC is the venue |
| `benchmarks/cc/paper-data` | `benchmarks/readings/tables/` (or `readings/drivers`) | holds drivers that produce tables |
| `benchmarks/cc/paper-data/reread-plan.cn.md`, `reread-manifest.json` | delete from public tree (schedule of windows, lists hosts) or move to `internal/` | |
| `benchmarks/cc/paper-data/records/e3-summary-29ea0a011.md` | `.../records/line-counts-and-faults.md` (drop hash) | check whether `records/` is in the tree (not seen in `ls-tree`; referenced only) |
| `benchmarks/cc/paper-data/w8-field-equality.*` | `saturating-vs-greedy-equality.*` | |
| `.../w9-module-operators.*` | `module-operator-counts.*` | |
| `.../w10-gt10k*.{mjs,csv}` | `size-band-gt10k*.{mjs,csv}` | |
| `.../e8-commit-{gen,diff,cost}.mjs` | `commit-check-cost-{gen,diff,cost}.mjs` | |
| `.../e3-recount.py`, `e3_loc.py` | `stage-line-counts.py`, `stage-lines-and-complexity.py` | |
| `benchmarks/cc/perf-w/` | `benchmarks/readings/alloc-sites/` | |
| `benchmarks/cc/hot/a1_fib_*..a5_collatz_*` | `fib_*`, `queens_*`, `permute_*`, `collatz_*` (drop class letters; `hotstages` stays) | |
| `benchmarks/cc/probes/v1_version_live.cml` | `benchmarks/readings/probes/version_live.cml` | |
| `benchmarks/w10/`, `docsgen/w10-throughput/` | `benchmarks/rule-match-throughput/`, `docsgen/rule-match-throughput/` | file `reading-2026-11-30.cn.md` -> `reading-initial.cn.md`, or drop the dated page |
| `benchmarks/e3_portability.py`, `e3_torch_gpu_context.py` | `gpu_portability_check.py`, `torch_gpu_context.py` | |
| `benchmarks/e5_rerun.py` | `training_tables_rerun.py` | |
| `benchmarks/e8_cold_start.py`, `e8-commit/` | `cold_start.py`, `commit-check-cost/` | |
| `benchmarks/e10_*.cml` | `benchmarks/second-order/{first_order_baseline,second_order_probe,call_grad_wrap,second_order_plain}.cml` | |
| `benchmarks/e12tvm` | `benchmarks/tvm-relax-exit` | |
| `benchmarks/e13` | `benchmarks/data-dependent-control` (files `l2a_early_exit.cml` -> `early_exit.cml` etc.; drop `l2x*`) | |
| `benchmarks/e14dyn` | `benchmarks/dynamic-batch-export` | |
| `benchmarks/e15continual` | `benchmarks/continual-lora` | |
| `benchmarks/e16gpu` (`t12a..e`) | `benchmarks/gpu-memory-throughput` (`memory.py`, `throughput.py`, `coldstart.py`, `multitenant.py`, `backends.py`) | |
| `benchmarks/e17attr` | `benchmarks/optimization-attribution` | |
| `benchmarks/d13_train_eval.py` | `train_eval_check.py` | |
| `benchmarks/lora/e9_*` | `lora/branch_probe.cml`, `branch_step.cml`, `ort_lora.py` | |
| `test/tools/e9diff/` | `test/tools/pipeline-differential/` (`pipeline_differential.py`) | output prefix `[E9]` -> `[differential]` |
| `test/plans/feat/opt/e9.plan.toml` | `opt/reduced_crashes.plan.toml` (id check) | |
| `scripts/check-e9-full.mjs` | `scripts/check-differential-full.mjs` | |
| `test/cases/opt/adb67e081/` | `test/cases/opt/reduced-from-differential/` | |
| `test/cases/probe/n4-chain`, `test/plans/feat/probe/n4-chain` | `train_acceptance_chain` | |
| `test/tools/h4-n3-driver.mjs` | `test/tools/graph-readings-two-ways.mjs` | |
| `showcase/c1-linear-logistic` ... `s1-stream-fib` | drop the prefix: `linear-logistic`, `mlp-mnist`, `char-transformer`, `vae`, `mcts`, `tree-lstm`, `diffusion-step`, `stream-fib` (low-confidence item; decide after the showcase plan page is settled) | |
| `showcase/c3-char-transformer/grow/stage1..8_*.cml` | keep (growth steps of the model, domain) | |

### 3.2 Matrix ids
Files: `a1_fib.cml`->`fib.cml`, `a3_queens.cml`->`queens.cml`, `a4_permute.cml`->`permute.cml`, `b1_mandelbrot.cml`->`mandelbrot_awfy.cml` (clash with the CLBG mandelbrot dir), `b4_sieve.cml`->`sieve.cml`, `c1_monte_carlo.cml`->`monte_carlo.cml`, `c2_mandelbrot_rows.cml`->`mandelbrot_rows.cml`, `c4_pfib.cml`->`parallel_fib.cml`.
Ids in `programs.tsv`, `run_cell.*` args, `expected/` names: use the existing `name` column (`fib`, `binary-trees`, `queens`, `permute`, `mandelbrot`, `nbody`, `spectral-norm`, `sieve`, `markov-chain`, `monte-carlo`, `mandelbrot-rows`, `pfib`) as the id; `expected/fib-check.txt`, `expected/fib-bench.txt`, etc. README table drops the A/B/C letters (the group letter means "recursion/numeric/parallel": write it as a `kind` column: `recursive`, `numeric`, `parallel`).

### 3.3 Env vars, output prefixes
- `CAMEL_RQ2_DATA|OUT|STAGE|STEPS|LR|EXPORT` -> `CAMEL_SECTIONS_DATA|OUT|SECTION|STEPS|LR|EXPORT` (note: README `benchmarks/README.md` already mentions `CAMEL_BENCH_EXPORT` for the same idea; unify with the `CAMEL_BENCH_*` family: `CAMEL_BENCH_DATA`, `CAMEL_BENCH_OUT`, `CAMEL_BENCH_SECTION`, ...).
- Output prefix `CAMEL_RQ2 <section> k=v` -> `SECTIONS <section> k=v` (`four_stage.cml` 14 sites, parser in `four_stage_check.py:97-100`, `c1_jit_invoke.py` filter at `:174`).
- Log prefix `[rq2]` -> `[local-rewrite]`; default data dir `benchmarks/artifacts/rq2` -> `benchmarks/artifacts/local-rewrite`.
- `[E9]` -> `[differential]`; `E8-COST`/`E8-DIFF`/`E8-A`/`E8-B` -> `COMMIT-COST`/`COMMIT-DIFF`/`COMMIT-WITH-CHECK`/`COMMIT-WITHOUT-CHECK`; `W10-RUN`/`W10-ROUTE` -> `MATCH-RUN`/`MATCH-ROUTE`; `CAMEL_E5_OUT` -> `CAMEL_BENCH_OUT`; `E16_BUNDLE` -> `GPU_BUNDLE`; `CAMEL_H9_VALUE`: check its use and name after what it holds.
- `Mode prelim|formal` -> `Mode noisy|quiet`... better `Mode record|strict` (`record` keeps a run taken under load and marks the row, `strict` refuses it); status `prelim-not-quiet` -> `under-load`.

### 3.4 Comments, desc strings
- Drop the code and say the property: `Row 4 (N1): a name of the same namespace block without the prefix` -> `Row 4: a name of the same namespace block without the prefix`; `E13/T5: a branched training step ...` -> `A branched training step ...`; `The H2 row of the RQ2 ablation: ...` -> `One window for the four sections ...`; `RQ1 classic suite: binary-trees.` -> `Classic suite: binary-trees.`; `(C24, AD/H1)` -> delete; `paper S5.5` -> `the eliminated-op ledger`; `the C2 step` -> `the MLP training step`; `(W8)` -> `(a join's value is a T?)`.
- Where the number is the only handle, replace with the technical reason in one clause and drop the pointer.
- Pointers to non-public pages (`internal/collab/...`, `generic-rule-instantiation-set-and-predicate`, `Camel-Archive/...`, hash `adb67e081`): delete or restate the reason.
- `docs/design/**/plan*.cn.md`, `docs/design-principles-log.cn.md`, `docs/roadmap.cn.md`, `docs/test-plans.md` carry dated rulings, role names, hosts, worktree paths: structural issue (they are dispatch/log pages). Recommend moving the plan and log pages to `internal/` and keeping the principle pages; do not try to reword line by line.

### 3.5 What a rename must update
- Moves of `benchmarks/rq1|rq2|rq3|e*|w10|cc/**` and `showcase/**`: the references found outside the moved trees:
  `benchmarks/README.md`; `benchmarks/cc/paper-data/*` (31 files cite rq1 paths: `README.md, cpp-three-part.mjs, crosslang-timing.mjs, crosslang-timing.meta.template.json, paper-data.mjs, reread-manifest.json, reread-plan.cn.md, size-sweep.mjs, startup-reading.mjs, startup-timed-main.cml, w8-field-equality.{mjs,csv}`; paper-data.mjs also builds paths with `path.join(ROOT,'benchmarks','rq1','matrix',...)` at `:207,742,743`, `size-sweep.mjs:125`, `cpp-three-part.mjs:84`, `startup-reading.mjs:82`); `docs/design/graph-store/plan-roundtrip.cn.md:740`; `docsgen/backend-speed-readings/README.cn.md`; `docsgen/w10-throughput/README.cn.md:57`; `src/stdlib/std/gir/json/gir_canonical.cpp:343`; `scripts/headers.mjs:206-221` (regexes `^benchmarks\/rq3\/capture\/*.py$` for license headers); `test/plan-selection.json:841-842` (path prefixes `benchmarks/rq1/`, `rq2/`, `rq3/` that select the smoke plan); `test/plans/feat/benchmarks/smoke.plan.toml` (`case =` paths, 13 + 10 entries and test names); `test/plans/feat/capture/lang_column.plan.toml:5,17,27,36`; `test/plans/feat/compile/gir.plan.toml:66,76,78`; `test/plans/feat/opt/analysis.plan.toml:41-60`; `test/plans/feat/tools/selfchecks.plan.toml:602,619`; `test/plans/perf/rq2_c1.plan.toml:39`; `test/plans/probe/ssa-path-write/corpus_arm.plan.toml:26`; `test/cases/opt/analysis/hot_profile_file.cml:1`; `test/cases/probe/ssa-residue/extract_cycle_wait_closure.cml:3`; `test/tools/selection-ast-scope.test.mjs:36,56-84`, `selection-rule-reason.test.mjs:44,61,70`, `selftest/run.mjs:1123` (these use `benchmarks/rq2/x.cml` as a synthetic path: need only any benchmarks subdir, keep the test meaningful by switching to a surviving dir name).
- Golden/generated files that must be regenerated, not hand-edited: `test/plans/feat/parse/golden/ast_hashes.txt` (path-keyed: 32 rq lines + the `benchmarks/e*`, `showcase/*`, `cc/*` `.cml` lines; the hash stays, the path changes), `test/selection/coverage-table.json` (25 rq lines plus other dirs), `test/selection/moved-entries.json` (add `old -> new` records for each renamed test entry; this file is the protocol for renamed ids, entries `benchmarks.rq1.*` / `benchmarks.rq3.*`, `perf.rq2_c1_jit_invoke`, `opt.e9.*`).
- `test/plans/feat/benchmarks/smoke.plan.toml` names embed the matrix id and `rq1`/`rq3`: renaming them also changes the entry names the selection tables cite (`moved-entries.json`).
- CMake, `.github`, `package.json`, `.husky`: no references to any of these paths (grep clean). `docs/test-plans.md`: no `rq`/`e9` path mentions found by the greps above; recheck after rename.

## 4. Checker gaps: proposed patterns (each with the condition that separates trace from domain word)

0. Scope: add `benchmarks`, `docs` (except pages that are explicitly logs, listed by path in one place), `docsgen`, `showcase`, `examples`, `cmake`, `promo`, `packaging`, `agents` to `dirs`, and `.md .json .py .csv .tsv .def .yml` to `exts`. Without this none of the other patterns see 80% of the traces.
1. RQ: `\bRQ[0-9]\b` (case-sensitive, any comment/field/string) plus path component `(^|/)rq[0-9]+(/|_|\.|$)` and env/prefix `CAMEL_RQ[0-9]`. Condition: "RQ" immediately followed by a digit is a research-question label; no domain word has that shape (0 false positives in the tree).
2. Experiment ids: `\bE[0-9]{1,2}/T[0-9]{1,2}\b`; `\bE[0-9]{1,2}-W[0-9]\b`; `^\[E[0-9]+\]` and `\bE[0-9]+-[A-Z]{2,}\b` (output prefixes); a path component `(^|/)e[0-9]{1,2}([-_][a-z0-9]+)*(/|\.)` under `benchmarks/` or `test/tools/`; and `\b(the |an? )?E[0-9]{1,2}\s+(differential|campaign|probe|baseline|table|protocol|measurement|run|scale probe|follow-up|reduced|first-order|second-order|three-way|re-?measurement)\b`. Condition: E<n> is a trace when it is a path component or an output prefix or is followed by a noun naming a study; plain `E` followed by digit is an exponent, a tensor name (`E2` fixtures in `tensor.plan.toml`) or an error code, so a bare `\bE[0-9]+\b` must NOT be used.
3. W labels: path component `(^|/)w[0-9]{1,2}[-_.]` under `benchmarks/`, `docsgen/`; output prefix `\bW[0-9]{1,2}-[A-Z]{3,}\b`; in comment text `\bW[0-9]{1,2}\b` only when the same comment contains one of `page|reading|row|cell|band|re-?read|ruler|guide|window|each-family` or a `(Wn)` is parenthesised after a clause ending (`\)\s*\(W[0-9]+\)` or `\(W[0-9]+(/W[0-9]+)?\)`); excluded when preceded by `@`, `x@`, `*` or followed by `^T`, `=` `\[`. Condition: weight matrices appear in arithmetic/shape context (`x@W1 [256,784]`, `W0 = {`), never as a parenthesised citation of a reading.
4. N labels: `\((N[1-9][0-9]?)(,\s*N[1-9][0-9]?)*\)` and `^(Row [0-9]+ )?\(?N[1-9]\)?:` in a desc field; not `{[0-9]:N[0-9]}` (format spec) and not within a code block of a design page that lists graph nodes (`N1  :tensor/sum`): condition = parenthesised citation or a leading label of a description sentence.
5. H labels: `\b(plan|report|row|merge|task|item|measurement)\s+H[0-9]{1,3}\b`, `\bMerge H[0-9]+\b`, `\bAD/H[0-9]\b`, `\b(?:C|D)-?[0-9]{2},?\s+AD/H[0-9]\b`, and `\bH[0-9]{2,3}\b` in comment text (3 digits are task numbers; a hidden size is written `H` alone or `H=`). Plain `H1`..`H9` only with the preceding nouns above.
6. Configuration/cause/row letters: `\b(configuration|config|cause|cell|row|class|program|class) [A-D][0-9]\b` and `\b[A-D][0-9] (`std::|`#|`tiles::)` and a table row starting `\| C[0-9] \| \`std::`. File names `(^|/)[a-d][0-9]_[a-z]` and `expected/[a-d][0-9]-(check|bench)\.txt` under `benchmarks/`. Condition: letter-digit prefix of a file name followed by `_word` is a row label; a variable `a1` never forms a file name with that shape in this tree (verify with a one-off run).
7. Step labels in plan pages: `\bS[0-9]{1,2}\s*[–-]\s*S[0-9]{1,2}\b`, `\bafter S[0-9]\b`, `（S[0-9]）`, `\b(defect|item|finding) A[0-9]\b`, `\bstep S[0-9]\b`. Condition: ranges and "after S<n>" are schedule statements.
8. Paper/venue: `\b(CC|ECOOP|ICPC|MLSys|TSE)[ -]?20[0-9]{2}\b`, `\b(CC|ECOOP|ICPC) paper'?s?\b`, `\bthe paper'?s?\s+(E|RQ|N|W|H|S|table|figure|§)`, `\bpaper S[0-9]`, `§[A-Z]\.[0-9]`, `Camel-Archive`, `Kogler7/`. Condition: a venue name with a year or "paper" are references to the authors' manuscript; the string "the paper" alone in a mathematical citation of a published paper (`Philox paper`) must not fire, hence the year / manuscript-label conditions.
9. Hash components: path component `(^|/)[0-9a-f]{7,40}(/|\.[a-z]+$)` and file names `-[0-9a-f]{9,40}\.`, plus prose `\b(result|pin|tip|record|at|since)\s+[0-9a-f]{9,40}\b`. The existing "bare hash resolves with `git cat-file`" rule is right for prose and should be reused for these (condition: resolves as a commit).
10. Internal pointers: widen `handoverAlternative` to `internal/` followed by anything except `tools/` and `tiles/internal` (use `(?<!tiles/)internal/(?!tools/|include)`), i.e. any `internal/<dir>/` reference from public code; add `Camel-Archive`, `OWNER-QUESTIONS`, `eval-readme`. Condition: the prefix `tiles/` marks the C++ directory `tiles/internal/` (90 of the 102 `src/` hits).
11. Host paths in any tree: `\b[A-Z]:\\(Temp|Projects|Users)\\`, `/home/(?!alice|user)[a-z0-9_-]+/` (reuses the existing `88zjwei`, `/home/zjwei` list), worktree names `Camel-wt\\`. Condition: drive-letter default paths in script parameters are one machine's layout.
12. Status/mode words: `prelim-not-quiet`, `\bprelim\b` outside the word `preliminary` in a measurement note: low value; prefer a rename instead of a pattern.
13. Test field `name`: add `\b(rq[0-9]|e[0-9]{1,2}|w[0-9]{1,2}|[a-d][0-9])_` as a leading token of a name segment (`benchmarks.rq1.a1_fib`) since the existing field scan reads names but has no code pattern for them.

## 5. Blast radius

Mechanical (comment/desc/prefix only, no path consumers):
- All comment/desc rewrites in `src/` (W8 x2, `(C24, AD/H1)` x3, N1/N3/N7 x4, E9 `commit_checks.h`, `canonical.h:33`, `gir_canonical.cpp:343`) and `test/` desc strings; `benchmarks/classic/*` line 1 headers (10), `benchmarks/README.md` headings, READMEs; paper-section cites in `benchmarks/e17attr`, `e3_*`, `e5_rerun`; `docs/` text.
- Output prefixes `W10-*` (producer `gen_w10.mjs`, consumer `run_w10.ps1`, plus README), `E8-*` (3 `.mjs`, `kit-smoke.plan.toml:10-15,54` expectations), `[E9]` (`e9diff.py`, `check-e9-full.mjs` regexes at `:120-139`), `[rq2]`, `CAMEL_RQ2*` (producer `four_stage.cml`, consumers `four_stage_check.py`, `c1_jit_invoke.py`): one-to-one text edits, but producer and consumer must change in the same commit; `kit-smoke.plan.toml` and `test/plans/perf/rq2_c1.plan.toml` assert some of these strings.

Touches paths that something depends on (do as a staged move with regenerated tables, one tree per commit):
1. `benchmarks/rq1`, `rq2`, `rq3` (101 paths): consumers listed in 3.5 (31 files under `benchmarks/cc/paper-data` build paths, two `test/plans` smoke entries sets with ~23 `case =` paths plus entry names, `test/plan-selection.json` path prefixes that decide which plan runs, `scripts/headers.mjs` regexes, `ast_hashes.txt`, `coverage-table.json`, `moved-entries.json`). Highest risk: the selection prefixes (a stale prefix silently stops selecting the smoke plan) and `ast_hashes.txt` (path-keyed golden; regenerate with the plan's own update mode, do not hand-edit).
2. `benchmarks/rq1/matrix` ids: `programs.tsv` is read by `paper-data.mjs`, `size-sweep.mjs`, `startup-reading.mjs`, `cpp-three-part.mjs`, `run_cell.sh|ps1`, `matrix.sh`, `main-body.mjs`; the id also forms `expected/<id>-bench.txt` names and `matrix-check.csv` rows. Renaming ids changes the CSV key readers rely on (readings drivers outside the tree, i.e. the paper's, read `matrix-bench.csv` by id). Coordinate with the owner of the readings drivers.
3. `test/tools/e9diff` + `scripts/check-e9-full.mjs` + `test/plans/feat/opt/e9.plan.toml` + `baseline.json` (a ratchet baseline keyed by the tool's name and the `[E9]` output): rename together with the selection table and `test/tools/progen/runner.py`, `scripts/plan-inventory.mjs:647`.
4. `test/cases/opt/adb67e081/` (cases referenced by `fold_arms.plan.toml` 7x, `e9.plan.toml` 6x, `plan-selection.json` 3x, `coverage-table.json`, `ast_hashes.txt` 5x) and `test/cases/probe/n4-chain`.
5. `showcase/c*/d*/i2/s1` (26 files under c3 alone cite `showcase/c3-...`; `test/plans/perf/showcase_*.plan.toml` 9 plans, `scripts/perf-gate.mjs:293-312` perf-gate names, `docs/design/gpu/plan*.cn.md`, `docs/technical/56_*, optim.md`, `docs/stdlib-reference.md`, `test/cases/perf/mlp_step.cml`, `test/cases/modules/autodiff/probe_library_grad.cml`, `test/cases/modules/optim/training.cml`, `src/stdlib/rulesets/jvp.cml`, `src/stdlib/transforms/jvp.cpp`, `test/plans/feat/compile/transforms.plan.toml`). Perf plan ids appear in the perf baseline (`test/perf-baseline.json`); a rename resets baselines unless the baseline keys are renamed too. Treat as optional/last.
6. `benchmarks/e*`, `w10`, `cc/*`: referenced from `benchmarks/cc/paper-data/*` (README, paper-data.mjs, reread-*), `docsgen/backend-speed-readings/README.cn.md`, `benchmarks/mechanism/counts.py`, `test/selection/coverage-table.json`, `ast_hashes.txt`. No `.github`/CMake dependency.
7. Env var renames (`CAMEL_RQ2_*`, `CAMEL_E5_OUT`, `E16_BUNDLE`, `CAMEL_H9_VALUE`) change an interface: any reading driver that sets them from outside this repository (the paper's driver scripts) must change in the same window.

Recommended order: (1) widen the checker (patterns above) and run `--list` to get the exact set; (2) comment/desc/prefix edits; (3) one move at a time with regenerated goldens in the same commit: `rq3` -> `rq2` -> `rq1` -> e9 family -> `e*` benchmark dirs -> `cc/` -> `w10` -> showcase prefixes.
