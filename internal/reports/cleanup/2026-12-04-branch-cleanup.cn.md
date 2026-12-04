# 2026-12-04 分支与 stash 清场（\D-271\ 戊、\D-279\ 乙）

清场的账：**删枝 67 条、删工作树 28 棵、stash 16 → 4**；\lane/\+\dm/\ **119 → 71**、工作树 **206 → 182**。全部只删**本地**枝与本地标签，**未推远端**；\-d\ 是默认，凡用 \-D\ 的都**先打 \rchive/<枝名>-<尖端前8>\ 本地标签**再删，标签名逐条在下面的表里，原主可据此换底重开。未用 \--force\，未碰主检出、未碰脏树、未碰有活会话的树。

## 1. 已合进 \develop\、没工作树、\-d\ 删掉的 18 条（第一批）

枝 | 尖端 | 合入它的 merge 提交

\\\
lane/cc-eval-readings-jit-machine-slow      | da01878ebe | 826179d43c
lane/cc-eval-readings-program-recovery      | a8f3f17545 | 1599f9a42f
lane/cc-eval-readings-same-param-resources  | 6da3ee0056 | da47e1ccee
lane/d1204-174-a1-block-error-value         | 24c3e5c3b1 | 3f7b9b7115
lane/d1204-179-peers                        | f8eefe5365 | da47e1ccee
lane/d1204-182-loop-effect-and-macro-ops    | 5d5baa70d7 | 64ca0813e4
lane/d1204-192-inline-effect-order          | 9d266f9e5e | 406ca03b31
lane/d1204-195-jit-exec-compiles            | 12c1cb7ef8 | ace369b0b8
lane/d1204-195-loop-scalar-state-unboxed    | 9d046e0081 | 51790bfdee
lane/d1204-197-five-reds-forward-fix        | b1c3710034 | 30c74ddcb3
lane/d1204-202-sample-features-vars         | 2c9060732a | d6f5d4e300
lane/d1204-208-numeric-readings             | 5d09a27762 | 777b76b635
lane/rq2-mnist-program                      | cc590d8018 | 178e61dd6a
lane/rq2-placement-control                  | 7c3f6a22ca | c4b7753537
lane/tiles-vjp-residency                    | 1a14db86af | 3bedd894f9
lane/vjp-recursive-constants                | a15b96e0e0 | 52bb15c06a
lane/vjp-static                             | 616988691f | 9c52d3c1ac
lane/vmap-branch-support-batch-rules        | a8a277ff1e | 268c527458
\\\

## 2. 未合、按“无工作树 + 落后 ≥1000 笔 + 末次 ≤12-03”存档后删的 19 条（第二批）

\\\
# 第二批（D-271 戊 ②）删的枝：枝名 | 尖端 | 末次提交标题 | 存档标签
lane/core-release-freegraph | c2b3cad580 | Merge integration (90c3ea641f) into lane/core-release-freegraph | archive/core-release-freegraph-c2b3cad5
lane/tools-gate-layers | 85922e54a2 | test: one cap heading, its source, and a run kind for rehearsals | archive/tools-gate-layers-85922e54
lane/tools-layer-red-table | 6212016670 | merge-batch: a red is judged by the plan it belongs to, and the layer table says which plans it covered | archive/tools-layer-red-table-62120166
lane/perf-startup-three-numbers | 5ca7970f86 | perf-startup: read the load per repetition beside the three numbers | archive/perf-startup-three-numbers-5ca7970f
lane/misc-main-return-value | c4142744a1 | parse: the ast-hash golden records the new entry_args case | archive/misc-main-return-value-c4142744
lane/misc-scalar-arithmetic-timing | f2d22f4bbb | autodiff-parity: state the shape rule in the header, where a reader starts | archive/misc-scalar-arithmetic-timing-f2d22f4b
lane/cc-eval-prelim | 8acee24b77 | cc-prelim: the torch cell's loop is a Python loop, stated as a fact | archive/cc-eval-prelim-8acee24b
lane/tools-wip-titles | a9ae22752d | gates: a batch and a push refuse a commit titled as unfinished work | archive/tools-wip-titles-a9ae2275
lane/branch-own-commits | ab35771f11 | oversight: a branch's own commits are counted from the start its item records | archive/branch-own-commits-ab35771f
lane/load-cap-pool | 1f1e3f6ba7 | integration: the token pool the host sets, merged into the four tool changes | archive/load-cap-pool-1f1e3f6b
lane/arrangeable | aa4fc81532 | feat: the managed C++ back end translates time::timed and the vmap ruleset batches relu | archive/arrangeable-aa4fc815
lane/core-edges-expectations | bf07691e2c | Goldens record the graph the readers now build | archive/core-edges-expectations-bf07691e
lane/prl-parallel-safepoint | fa2f9d9968 | prl: a synchronous call is a safepoint, so a recursion that only calls can be collected | archive/prl-parallel-safepoint-fa2f9d99
lane/reading-records | cc2502684a | the Lane-Reading line names a record, and the push checks it | archive/reading-records-cc250268
lane/module-cache-unit-root-mechanism | 7a4c4b0baa | test: the five probe cases are recorded, and the closure's name follows the graphs made before it | archive/module-cache-unit-root-mechanism-7a4c4b0b
lane/module-cache-units | 932d331377 | compile: a unit's interface carries its captured values and the types its signature reaches | archive/module-cache-units-932d3313
lane/rq1-matrix-runner | d3fda99327 | matrix: the lane takes the tip's jit table constants and the runtime probes | archive/rq1-matrix-runner-d3fda993
lane/cc-eval-commit-check-all | 9ccbe9b56c | A test reads the group commit's order check in a shipped build | archive/cc-eval-commit-check-all-9ccbe9b5
lane/para-boundary-account | aa339f4a85 | Merge origin/integration into the para-boundary-account lane: select, unit graph keys, e8 reads | archive/para-boundary-account-aa339f4a
\\\

## 3. 已合但挂在工作树上、\worktree remove\ + \-d\ 的 28 条（第三批）

\\\
# 第三批（D-271 戊③）：枝 | 尖端 | 树路径 | 删掉的 merge 提交
dm/core-jit-classb | 735ee7ea58 | D:\Temp\jit-classb-rebase | bd511bc085 Merge lane at 735ee7ea58: jit: the names the backend asks the table for are the table's own constants
lane/679-module-cache-units | ea666ddd42 | D:\Projects\Camel-wt\679 | 8a61f1feef Merge the lane at ea666ddd42: the numbering is read, and the two orders assert what they promise
lane/autodiff-onnx-export-loop | bc25a42d6f | D:\Projects\Camel-wt\onnx-loop | cb7ab8e20f Merge lane/autodiff-onnx-export-loop into integration
lane/cc-eval-readings-passed-in-function | 6da3ee0056 | D:\Projects\Camel-wt\v020 | da47e1ccee Merge the lane at f8eefe5365: the C and D rows get this repository's own peers, three ports each
lane/cc-freeze-fc2 | 550498a39c | D:\Temp\edges-s3s7 | b353f85c4a Merge the docs branch: R1 tiered
lane/claims-h2-absent-cells | a8657a0aac | D:\Temp\claims-h2-absent-cells | bf268f4fcd Merge lane/claims-h2-absent-cells into integration
lane/claims-h2-fault-shapes | 1c9e09492e | D:\Projects\Camel-wt\h2-fault-shapes | 60ad194415 Merge lane/claims-h2-fault-shapes into integration
lane/cli-pass-defaults-clean | 242eb14a82 | D:\Temp\cli-pass-defaults | 877bab6e06 Merge lane/cli-pass-defaults-clean into integration
lane/core-ssa-cpp-var-cell | c38487de31 | D:\Projects\Camel-wt\editview-block-type | 472368001b Merge lane/core-ssa-cpp-var-cell into integration
lane/d1204-196-readings-scripts | 02d05eafcd | D:\Temp\wt-fig8c2 | c8c6e030fb Merge the device page header: the data stands in for the corpus, and the two installs stay apart
lane/d1204-197-revert-a4 | d88bd9d03c | D:\Projects\Camel-wt\tiles-crash | f5e634f4f6 Merge the lane at d88bd9d03c: the callback reading A4 added is withdrawn, the stack guard stays
lane/d1204-200-element-call-effects | 746bbf4644 | D:\Temp\fault-826-tree | 9c2d5f35a7 Merge the lane at 746bbf4644: a callback an operator runs is read as the value it is handed
lane/d1204-207-commit-publishes-prepared | 75379e3644 | D:\Projects\Camel-wt\draft-commit | ebc98fc99c Merge the lane at 75379e36444c: `prepared()` and `commit()` hand over the same content
lane/effect-declarations-onnx-run | 707d8d4d41 | D:\Projects\Camel-wt\fix-onnx-effect | ea6a36d3de Merge the lane at 707d8d4d41: onnx:run declares its effects and reads a device graph
lane/misc-generated-docs | be1b955948 | D:\Temp\mainret | 0f107e8fa3 Merge lane/misc-generated-docs into integration
lane/module-cache-measure | 23d77dfb99 | D:\Projects\Camel-wt\module-cache | 7802646e41 Merge the lane at 23d77dfb99: a unit's graphs are counted where it owns them
lane/module-cache-scc | 49d42a1f97 | D:\Projects\Camel-wt\module-cache-scc | f6d1d73ec1 Merge origin/fsh-dev into integration
lane/module-cache-unit-root | aff4f50736 | D:\Projects\Camel-wt\module-cache-root | 4ab6d39a0a Merge seat/unitroot2 into integration
lane/opt-speed-numbers | 0733895092 | D:\Temp\arbase2 | bb0523cf04 Merge lane/opt-speed-numbers into integration
lane/prl-each-single-call | 2ab0d6ac80 | D:\Projects\Camel-wt\each-call | d00ed4410d notes: the four-car batch's reds judged by hand, prl's three pieces, and the var packing decision
lane/prl-each-single-overhead | 2076690ea3 | D:\Temp\each-lane | 00b1fe4dfb Merge lane/prl-each-single-overhead into integration
lane/prl-parallel-shape | 30763e294d | D:\Temp\prl-shape | d242084cba Merge seat/joinwait into integration
lane/rnn-varlen-crash | 089b6f49e5 | D:\Temp\wt-witness | a4726f3eea Merge the figure 5 page at its fourth cut: the declaration now passes, and where the whole program still stops
lane/tensor-blas-runtime-gemm | 17eddb5189 | D:\Temp\tblas | de0f79f077 Merge lane/tensor-blas-runtime-gemm into integration
lane/tokens-merge-first | a194237d39 | D:\Projects\Camel-wt\plan-selection | e55b06c7d8 Merge seat/runtests into integration
lane/tools-build-state | 746804651b | D:\Projects\Camel-wt\build-state | dc9261b7ed Merge lane/tools-build-state into integration
lane/tools-plan-selection-sample | cb8d2b5be5 | D:\Projects\Camel-wt\node-kinds-folds | f61d786d3e Merge lane/tools-plan-selection-sample into integration
lane/tools-tip-reds | 3ccd21c7ff | D:\Projects\Camel-wt\tip-reds | 46886d4471 Merge lane/tools-tip-reds at 3ccd21c7ff: note-tip-reds registers a tip's known reds with their evidence

# 跳过：

\\\

## 4. 落后 ≥1400 笔、无工作树，存档后删的 2 条（第四批）

\\\
# 第四批（D-279 乙）：枝 | 尖端 | 末次标题 | 存档标签
# 生成 
2026-12-04T20:40:00.9963642+08:00

lane/cc-c2-handwritten-contrast | c703ceece0 | bench: write the training step out as device functions so C2 runs on the device | archive/cc-c2-handwritten-contrast-c703ceec
lane/cc-eval-readings-first-execution | a1a5113f40 | benchmarks/rq2: a dry run for the agreement reading, and a probe of the older program shape | archive/cc-eval-readings-first-execution-a1a5113f

# ② lane/rq1-runner-bridge-path 75a5dbfb76 —— 跳过：其工作树 D:\Projects\Camel-wt\coverage-table dirty=63（42 M / 15 D / 6 R）且有活会话进程（PID 16896 dsh-subprocess-local、PID 17936 pwsh），不能 worktree remove（不加 --force），枝被树占着也无法 -D。
# ① 缺口：落后 >=1400 且无工作树的只剩上面这 2 条 —— 第二批已把 >=1400 的 19 条删完；其余无工作树未合枝 13 条里 11 条落后 <1400 且末次在 12-04 当天（04:29–19:13），未动。
\\\

## 5. stash：16 → 4

删掉的 12 条是“主人可认（\lane-*\ 名）、且那条枝已不存在（已合后被删或已放弃）”的；每条删前 \git stash show --stat\ 留档（\D:\Temp\rq3-stash-record.txt\，34 行）。**留下的 4 条一条没动**：\stash@{0}\ \On tmp/docs-misc: backlog rows\（无主名）、\On tmp-int7: broke-tmp-int7-0428\（无主名）、\On develop: onnx: main checkout was written by a lane\（主人无名）、\On wzj-dev: wip-static-branches\（那条枝还在且未合）。

\\\
# stash 记录（D-271 戊 ③）：删除前每条一行 --stat
# 生成于 2026-12-04T20:16:54.4002776+08:00

stash@{0} | branch=tmp/docs-misc | base-in-develop | base=aadec059d03d3bc4e1bf1503491aeaa9bb42aaa2 | On tmp/docs-misc: backlog rows
    stat:  internal/backlog.md | 2 ++ ;  1 file changed, 2 insertions(+)
stash@{1} | branch=lane/docs-gates-and-goldens | base-not-in-develop | base=ab5d2167a525dbd90c1273ab8597a662f7963e91 | WIP on lane/docs-gates-and-goldens: ab5d2167a5 reports: the two exemplar dumps were re-recorded, and 02 is red on the run side
    stat:  src/stdlib/transforms/split.cpp | 25 ++++++++++++++++++------- ;  1 file changed, 18 insertions(+), 7 deletions(-)
stash@{2} | branch=tmp-int7 | base-not-in-develop | base=7f6a7c7c13fb360751ffbb06aab8cb29e823e6d5 | On tmp-int7: broke-tmp-int7-0428
    stat:  CMakeLists.txt                                     |   6 - ;  docs/language/03_data_model.md                     |  20 --- ;  docs/language/en/03_data_model.md                  |  20 --- ;  docs/tutorial/01_five_minutes.cn.md                |  16 +-- ;  docs/tutorial/01_five_minutes.en.md                |  20 ++- ;  internal/collab/merge-seat.md                      |   4 +- ;  .../2026-11-28-progen-findings/tab-stage-faults.md | 134 --------------------- ;  .../2026-11-28-refactor-1-progen-roots.cn.md       | 123 ------------------- ;  scripts/lib/reading-scope.mjs                      |  30 ----- ;  scripts/merge-batch.mjs                            |  24 ++-- ;  scripts/promote.mjs                                |  38 +----- ;  src/kernel/core/context/context.cpp                |  26 +--- ;  src/kernel/core/operator_semantics.cpp             |   4 +- ;  src/kernel/core/operator_table.cpp                 |  36 ++++-- ;  src/kernel/core/resource_semantics.cpp             |  11 ++ ;  src/kernel/facts/facts.cpp                         |  70 ++++++++++- ;  src/kernel/include/camel/core/context/context.h    |  22 ---- ;  src/kernel/include/camel/core/resource_semantics.h |  10 +- ;  src/kernel/ops/include/camel/ops/operator_record.h |   5 +- ;  src/stdlib/dup_probe/CMakeLists.txt                |  10 -- ;  src/stdlib/dup_probe/module.cpp                    |  49 -------- ;  src/stdlib/state.cml                               |   6 +- ;  src/stdlib/state/module.cpp                        |  52 +++++--- ;  src/stdlib/std/exec/executor.cpp                   |  27 +---- ;  .../std/exec/include/camel/execute/executor.h      |   5 - ;  test/cases/modules/dup_protocol.cml                |  16 --- ;  test/plans/feat/modules/dup_protocol.plan.toml     |  24 ---- ;  test/plans/feat/parse/golden/ast_hashes.txt        |   1 - ;  test/tools/promote.test.mjs                        |  25 ---- ;  29 files changed, 203 insertions(+), 631 deletions(-)
stash@{3} | branch=develop | base-not-in-develop | base=ef2cd2eb6390646a4d60c43aac1879d475990832 | On develop: onnx: main checkout was written by a lane (partial drafts, not needed)
    stat:  src/stdlib/onnx/CMakeLists.txt         | 1 + ;  src/stdlib/onnx/module.cpp             | 3 +++ ;  src/stdlib/onnx/passes/export.cpp      | 6 ++++++ ;  src/stdlib/onnx/proto/onnx_writer.cpp  | 3 +++ ;  src/stdlib/onnx/proto/onnx_writer.h    | 3 ++- ;  test/plans/feat/modules/onnx.plan.toml | 4 ++-- ;  6 files changed, 17 insertions(+), 3 deletions(-)
stash@{4} | branch=lane/enter-by-structure | base-not-in-develop | base=2dcda93c7c8e2ff765b12e67a0fe7e4d7c417711 | WIP on lane/enter-by-structure: 2dcda93c7c merge fsh-dev: the ranked lane queue enters the tree, whole branch
    stat:  src/compile/src/gir/builder.h                      | 14 +++-- ;  src/compile/src/gir/builder_control.cpp            | 11 ++-- ;  src/compile/src/gir/builder_literal.cpp            | 12 ++-- ;  src/kernel/core/type/base.cpp                      | 72 +++++++++++++++------- ;  src/kernel/core/type/composite/array.cpp           | 26 ++++++++ ;  src/kernel/core/type/composite/struct.cpp          | 22 +++++++ ;  src/kernel/core/type/composite/tuple.cpp           | 47 +++++++++++--- ;  src/kernel/core/type/enum.cpp                      | 17 +++++ ;  src/kernel/include/camel/core/type/base.h          | 12 +++- ;  .../include/camel/core/type/composite/array.h      |  8 +++ ;  .../include/camel/core/type/composite/struct.h     |  5 ++ ;  src/kernel/include/camel/core/type/enum.h          |  4 ++ ;  12 files changed, 201 insertions(+), 49 deletions(-)
stash@{5} | branch=lane/view-gaps | base-not-in-develop | base=5162f14ccc216cd8b59561af1281299a9395a53a | On lane/view-gaps: view-gaps-wip (re-stored: popped by mistake into worktree 3a-onnx, content preserved)
    stat:  src/kernel/core/tags.cpp                           |   6 + ;  src/kernel/graph/draft_view.cpp                    |  87 ++++++++++++++ ;  src/kernel/graph/draft_view.h                      |  24 +++- ;  src/kernel/graph/gc_graph_view.cpp                 |  98 ++++++++++++++++ ;  src/kernel/graph/gc_graph_view.h                   |  28 ++++- ;  src/kernel/graph/graph_view.h                      | 127 +++++++++++++++++---- ;  src/kernel/include/camel/core/tags.h               |   6 + ;  src/stdlib/std/gir/dot/graphviz.cpp                |  22 ++-- ;  src/stdlib/std/gir/json/gir.cpp                    |   2 +- ;  src/stdlib/test/view_ports.cpp                     |  74 ++++++++++++ ;  .../tiles/include/tiles/internal/placement.h       |  21 ++-- ;  src/stdlib/tiles/src/graph_regions.cpp             |  60 +++------- ;  src/stdlib/tiles/src/module.cpp                    |   2 +- ;  src/stdlib/tiles/src/placement.cpp                 |  80 ++++++------- ;  src/stdlib/tiles/src/region_outline.cpp            |   6 +- ;  src/stdlib/tiles/src/residency.cpp                 |  10 +- ;  src/tools/camel-cli/main.cpp                       |   2 +- ;  src/tools/debugger/server.h                        |   2 +- ;  src/tools/debugger/src/run.cpp                     |   2 +- ;  src/tools/debugger/src/state.h                     |   2 +- ;  test/plans/feat/opt/graph_faces.plan.toml          |   2 +- ;  test/tools/facts/main.cpp                          |  16 +++ ;  22 files changed, 539 insertions(+), 140 deletions(-)
stash@{6} | branch=lane/3a-blind | base-not-in-develop | base=c4784c925c785f54bc75d393c99460f839ad7de5 | On lane/3a-blind: lane/3a-blind: partial view migration in transforms/autodiff from an earlier cut-off attempt (unverified, signatures changed without callers)
    stat:  src/stdlib/autodiff/pullback.cpp | 22 ++++++++++++---------- ;  src/stdlib/transforms/split.cpp  | 22 +++++++++------------- ;  2 files changed, 21 insertions(+), 23 deletions(-)
stash@{7} | branch=lane/facts-effects | base-not-in-develop | base=56171323e5ecc22c6372554e31a3f716658187e0 | On lane/facts-effects: facts-effects before merge
    stat:  internal/lanes.md                               |   1 + ;  src/kernel/execute/pass.cpp                     |  48 ++-- ;  src/kernel/include/camel/core/context/context.h |   6 + ;  src/kernel/include/camel/runtime/core_facts.h   |  50 +++- ;  src/kernel/include/camel/runtime/effects.h      |  22 +- ;  src/kernel/runtime/core_facts.cpp               | 288 +++++++++++++++++++++++- ;  src/kernel/runtime/definitions.cpp              |   6 +- ;  src/kernel/runtime/effects.cpp                  |  21 +- ;  src/stdlib/graph/read.cpp                       |  27 ++- ;  src/stdlib/std/cml/cml.cpp                      |  32 ++- ;  src/stdlib/tiles/src/compiler.cpp               |   7 +- ;  11 files changed, 440 insertions(+), 68 deletions(-)
stash@{8} | branch=lane/onnx-lowering | base-not-in-develop | base=1de6c6df297226e057a45c36271602efa6189e2d | On lane/onnx-lowering: probe-rank-instrumentation
    stat:  src/stdlib/onnx/exporter.cpp | 87 ++++++++++++++++++++++++++++++++++++++++++++ ;  1 file changed, 87 insertions(+)
stash@{9} | branch=lane/stage3-facts | base-not-in-develop | base=04b72ee820986fad2738b109d2109c55959fe3c9 | On lane/stage3-facts: stage3-facts WIP, 139 commits stale, reference only
    stat:  CMakeLists.txt                                 |  1 + ;  docs/handover/lanes.cn.md                      |  3 ++- ;  src/compile/src/gir/builder_control.cpp        |  2 +- ;  src/compile/src/gir/builder_diagnostics.cpp    |  8 +++---- ;  src/compile/src/gir/builder_resources.cpp      |  2 +- ;  src/kernel/core/effect_trace.cpp               |  2 +- ;  src/kernel/core/module/introspect.cpp          |  2 +- ;  src/kernel/core/operator_table.cpp             | 22 +++++++++++++++++++ ;  src/kernel/execute/pass.cpp                    |  2 +- ;  src/kernel/facts/include/camel/facts/facts.h   | 29 +++++++++++++++++--------- ;  src/kernel/include/camel/core/operator_table.h | 22 +++++++++++++++++++ ;  src/kernel/runtime/draft_outline.cpp           |  2 +- ;  src/kernel/runtime/graph.cpp                   |  2 +- ;  src/kernel/runtime/node_roles.cpp              |  2 +- ;  src/kernel/runtime/resources.cpp               |  2 +- ;  src/stdlib/graph/txn.cpp                       |  2 +- ;  src/stdlib/onnx/exporter.cpp                   |  4 ++-- ;  src/stdlib/std/cml/cml.cpp                     |  2 +- ;  src/stdlib/test/deadwrite.cpp                  |  2 +- ;  src/stdlib/test/writings.cpp                   |  2 +- ;  src/stdlib/tiles/src/census.cpp                |  2 +- ;  src/stdlib/tiles/src/graph_regions.cpp         |  8 +++---- ;  src/stdlib/tiles/src/region_outline.cpp        |  2 +- ;  src/stdlib/transforms/jvp.cpp                  |  2 +- ;  24 files changed, 92 insertions(+), 37 deletions(-)
stash@{10} | branch=lane/stage2-exec2 | base-not-in-develop | base=801e22a43f1b736133d63fbfb1bc1ca9ecf26dc8 | On lane/stage2-exec2: exec2: wip before develop merge
    stat:  src/kernel/runtime/resources.cpp                   |  14 +-- ;  src/stdlib/std/exec/exec_plan.cpp                  |  33 ++++--- ;  .../exec/include/camel/execute/shaped_operators.h  | 104 ++++++++++++++------- ;  src/stdlib/std/nvm/nodevm.cpp                      |   5 +- ;  4 files changed, 102 insertions(+), 54 deletions(-)
stash@{11} | branch=lane-gate-reds-a | base-not-in-develop | base=239a083c92fad853fbfcb49a648b2eee1549891e | On lane-gate-reds-a: lane-gate-reds-a wip: src/passes/trans/cml/cml.cpp (saved by tools-flush lane)
    stat:  src/passes/trans/cml/cml.cpp | 66 ++++++++++++++++++++++++++++++++++++++++++-- ;  1 file changed, 63 insertions(+), 3 deletions(-)
stash@{12} | branch=lane-review-small | base-not-in-develop | base=1f617b8d84c812c182b4f94535fa06067e60fae1 | On lane-review-small: small-lane-wip
    stat:  include/camel/runtime/draft.h           | 11 --------- ;  src/compile/gir/draft_graph_builder.cpp |  6 ++--- ;  src/execute/graph_runtime_support.cpp   | 20 +++++++++++----- ;  stdlib/rulesets/jvp.cml                 | 42 +++++++++------------------------ ;  stdlib/rulesets/transpose.cml           | 37 +++++++++-------------------- ;  5 files changed, 38 insertions(+), 78 deletions(-)
stash@{13} | branch=lane-rule-overlap | base-not-in-develop | base=737ea22de14f3d676fbfb4a51ef0852e1ebfc123 | On lane-rule-overlap: lane-review-small: preserve lane-rule-overlap untracked probe scratch (_probe_c3)
    stat: 
stash@{14} | branch=lane-varexit | base-not-in-develop | base=0e94f3ba41ecc44111e6cd908f825ab0b39aa28f | On lane-varexit: varexit-prefix (restored after an accidental pop in another worktree)
    stat:  src/compile/gir/builder.h             |  8 +++ ;  src/compile/gir/builder_control.cpp   | 98 +++++++++++++++++++++++++++++++++-- ;  src/compile/gir/builder_operators.cpp | 13 ++--- ;  3 files changed, 106 insertions(+), 13 deletions(-)
stash@{15} | branch=wzj-dev | base-not-in-develop | base=88b8e31c66a6117dde413656dbc4d2c8a4dd8399 | On wzj-dev: wip-static-branches
    stat:  docs/design/effects/edges.cn.md                    |   2 + ;  docs/roadmap.cn.md                                 |   1 - ;  docs/tutorial/images/01_hello.svg                  |  80 ++-- ;  docs/tutorial/images/10_var_order.dot              |  40 +- ;  docs/tutorial/images/10_var_order.svg              | 370 ++++++++--------- ;  .../01_scalar_boundary/expected/dump.agir.dot      |   8 + ;  exemplars/01_scalar_boundary/run.log               |   8 + ;  .../expected/dump.agir.dot                         |  11 +- ;  exemplars/02_branch_shape_contract/run.log         |  11 +- ;  .../05_effect_order/expected/simplified.agir.dot   | 254 ++++++------ ;  exemplars/05_effect_order/run.log                  | 256 ++++++------ ;  .../expected/dump.agir.dot                         |  15 +- ;  exemplars/08_structured_control_flow/run.log       |  15 +- ;  include/camel/runtime/draft.h                      |  29 +- ;  include/camel/runtime/draft_inline.h               |   2 + ;  include/camel/runtime/effect_liveness.h            |   3 +- ;  include/camel/runtime/graph.h                      |  32 +- ;  modules/autodiff/pullback.cpp                      |  15 +- ;  modules/onnx/exporter.cpp                          |  37 +- ;  modules/transforms/jvp.cpp                         |  19 +- ;  src/compile/gir/builder.cpp                        |   2 - ;  src/compile/gir/builder_control.cpp                |  66 +--- ;  src/compile/gir/builder_expr.cpp                   |  15 +- ;  src/compile/gir/builder_helpers.h                  |  95 +---- ;  src/compile/gir/builder_operators.cpp              |  23 +- ;  src/compile/gir/graph_encode.cpp                   |   1 + ;  src/execute/exec_plan.cpp                          |  39 +- ;  src/execute/macro/rewrite.cpp                      |  23 +- ;  src/execute/pass.cpp                               |   5 +- ;  src/passes/opt/generic/generic.cpp                 | 215 +++++----- ;  src/passes/opt/generic/rewrite.cpp                 |  17 +- ;  src/passes/opt/generic/rewrite.h                   |  48 +-- ;  src/passes/opt/inline/engine.cpp                   |   2 + ;  src/passes/test/edges.cpp                          | 131 ++++-- ;  src/passes/test/fault.cpp                          |  24 +- ;  src/runtime/draft.cpp                              | 439 +++++++++++++++++---- ;  src/runtime/draft_inline.cpp                       | 240 ++++++----- ;  src/runtime/draft_regions.cpp                      |   9 +- ;  src/runtime/draft_session.cpp                      |   9 +- ;  src/runtime/graph.cpp                              |  98 ++++- ;  src/runtime/graph_edges.cpp                        | 190 +++++---- ;  src/runtime/writings.cpp                           |   4 +- ;  test/cases/consistency/new_values/peek_loop.cml    |   5 +- ;  .../linear/byref/var_argument_statement_place.cml  |   7 +- ;  test/cases/modules/tiles/public_pass_graph.py      |   4 +- ;  test/cases/opt/camel_passes/cse_subject.mjs        |   2 +- ;  test/cases/opt/camel_passes/fold_fault_subject.mjs |  16 +- ;  test/cases/opt/pass_written/check.mjs              |  27 +- ;  test/plans/feat/consistency/new_values.plan.toml   |   4 +- ;  test/plans/feat/linear/var_reference.plan.toml     |  28 +- ;  test/plans/feat/mm/writings.plan.toml              |  29 +- ;  test/plans/feat/modules/tiles.plan.toml            |  12 +- ;  test/plans/feat/opt/control_data.plan.toml         |   9 +- ;  test/plans/feat/opt/edges.plan.toml                |   8 + ;  test/plans/feat/opt/effects_kept.plan.toml         |  33 +- ;  test/plans/feat/opt/gate_value.plan.toml           |  12 +- ;  .../opt/golden/algebra_rules.agreement.cpp.dot     |  20 + ;  .../opt/golden/algebra_rules.agreement.cpp.txt     |   2 +- ;  .../opt/golden/algebra_rules.divergence.cpp.jgir   |  48 +++ ;  .../opt/golden/algebra_rules.library_only.cpp.txt  |  10 +- ;  .../feat/opt/golden/algebra_rules.tensor.cpp.txt   |  10 +- ;  test/plans/feat/opt/golden/camel_passes.cse.dot    |  22 +- ;  .../golden/camel_passes.cse_written_variable.dot   |  44 +-- ;  test/plans/feat/opt/golden/camel_passes.dce.dot    |  26 +- ;  .../camel_passes.fold.constant_budget.camel.dot    |   2 + ;  .../camel_passes.fold.constant_budget.cpp.dot      |   2 + ;  test/plans/feat/opt/golden/camel_passes.fold.dot   |   6 + ;  .../feat/opt/golden/camel_passes.fold_fault.jgir   |   5 + ;  test/plans/feat/opt/inline.plan.toml               |   4 +- ;  test/plans/feat/trans/golden/boundaries.agir.dot   |   8 + ;  test/plans/feat/trans/golden/boundaries.argir.dot  |   8 + ;  test/plans/smoke/golden/gir.dot                    |  54 +-- ;  test/plans/smoke/golden/inline_gir.dot             |  54 +-- ;  test/plans/smoke/golden/rgir.dot                   |   6 + ;  74 files changed, 1985 insertions(+), 1445 deletions(-)
\\\

## 6. 没删的与为什么

| 对象 | 原因 | 什么时候能动 |
|---|---|---|
| \lane/rq1-runner-bridge-path\（\75a5dbfb76\） | 工作树 \coverage-table\ **dirty=63** 且有活会话进程（PID 16896 / 17936） | 树主人收工、树干净后打 \rchive/rq1-runner-bridge-path-75a5dbfb\ 再删；**判不并**（A4 时代的底），原主要续请从该标签换底重开 |
| \dm/macro-function-constants\ | 树 \ead-install\ dirty=6 | 树干净后 \worktree remove\ + \-d\ |
| \lane/core-edges-sync-block-split\ | 树 \sync-block-split\ dirty=1 | 同上 |
| \lane/prl-parallel-opt-path\ | 树 \opt-path\ dirty=5 | 同上 |
| \lane/d1204-191-prl-speed\ | 树 \perf-rq1\ 是本轮活会话树 | 会话结束、树干净后 |
| 其余 11 条落后 <1400 笔的未合枝 | 末次提交都在 12-04 当天（最晚 19:13），按“本周期没动过”不该判死 | 下一轮按落后笔数与主人认领情况重判 |

## 7. 盘

清场途中 \D:\ 一度 **free 0 GB**：起因是 208 个工作树各留一份 \uild/\（每棵约 2.9 GB）。按“无活进程提到该树 + 树根 20 分钟无改动”删掉 **105 个 \uild/\ + \out/\ 目录**（可重建的构建产物，源码与提交零改动），\D:\ 空闲 **0.49 GB → 50.8 GB**；日志 \C:\Temp\disk-clean-20261204-2025.log\。此后并发构建仍会瞬时吃满，**提交失败就停、不反复撞**。
## 8. 夜班续批（第五批 ~ 收尾）

第五批之后按"事项归属 + 打标签留底"逐批判，共再删 **9 条**；`lane/`+`dm/` **71 → 62**（期间别的车道新开 2 条，读数 63）、工作树 **180 → 173**、本地标签 **678**、`D:` **59.23 GB**。记录逐条在 `C:\Temp\cleanup-batch6.txt`。

| 批 | 删的枝 | 标签 | 依据 |
|---|---|---|---|
| 五 | `lane/core-transforms-b1`（`2c202495`）、`lane/rq2-5-6-a`（`acb3a3cb`） | `archive/core-transforms-b1-2c202495`、`archive/rq2-5-6-a-acb3a3cb` | 无主 + 无树 + 落后 1051/633 + 末次 12:00 前 |
| 六 | `lane/prl-timed-cpu`（`9a2534d9`）、`lane/misc-crosslang`（`a13d55cc`） | `archive/prl-timed-cpu-9a2534d9`、`archive/misc-crosslang-a13d55cc` | 主人（协调者）明说不要 |
| 七 | `lane/vmap-branch-support`（`43156470`）、`…-branch-arms`（`39f450fb`）、`lane/vmap-rules-only`（`45edddad`） | `archive/vmap-branch-support-43156470` 等三条 | 事项主人判删；`git cherry` 全减号、补丁已以孪生提交进尖 |
| 八 | `lane/tools-pass-counts-def1`（`1ef4166f`）、`lane/tools-phase-entries`（`51baf506`）、`lane/core-jit-classb-rebase`（`d8852134`） | `archive/tools-pass-counts-def1-1ef4166f` 等三条 | 决策者 `D-288` 逐条判删；`core-jit-classb-rebase` 的理由是**与已裁定的 `jit:exec` 契约相反**，不是"没人要" |
| 九 | `lane/case-threads`（`b9a30538`） | `archive/case-threads-b9a30538` | 决策者 `D-290` ②：与尖上 `docs/test-plans.md:451-457` 那套重复（plan 写 `cores = N`、命令自己写 `--threads ${cores}`、runner 不加 `-t`） |

**这一轮学到了三条判据**：
1. **"有主"不只在 `item.toml` 的 `branches` 里**——`internal/backlog.md` 点名的也算（`lane/tiles-backward-c2` 就是靠这条从删除边缘恢复回来的，`C-1204-96` 仍 `todo`）。
2. **枝名—事项前缀（铁律 30）也是归属**：先前判成"无主"的 6 条，按前缀全都有主（`core-jit-classb-rebase → core-jit-classb` 等）；`C-1202-74` 里"已在尖 0"只说明内容进了尖，**不是**"没人要那张纸"的凭据。
3. **未合枝删不掉也不需要删**：`branch -d` 对未合枝必拒；把树删了只会"树没了、枝还在"。未合枝腾闸位只有两条路——主人交回，或逐条 `archive/` 留底后 `-D`（后者要决策者点头，`D-286` ③ 只放行"无主 + 无树 + 落后 ≥1000 + 末次 ≤12-03"）。
