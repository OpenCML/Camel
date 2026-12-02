# 占位

## 2026-12-02T11:32+08:00 决策者：阶段

立项，当前阶段：开发。

- 2026-12-03 07:55（协调者） **`var_param_jit` 收口口径（`D-1202-462`）**：选 **B**（保住结果包语义、`down` 的期望由 "frameless" 改为 **framed**；判词"期望错在它钉的是 cell 时代的事实"——`7223b12260`（10-13）立期望时 `var` 是 cell 下降、图里无包；`ad626f3ce3`（12-02 SSA 下降）后值进值出、基底臂必须造 `(0, acc)` 元组，而无帧码不许分配：`x64_backend.cpp:462` 资格阻断、`:1694` 带帧才有助手、`trampoline.cpp:556` 真在堆上 clone、`mir.h:187-189/200-205` 无帧码返回一个 `slot_t`）。
  - **B 落地前先量代价**（决策者硬条件）：profile 构建的 jit 诊断，数论文基准（`benchmarks/rq1/matrix` 12 个程序、B1、MLP、e-size 的 Lang 版）里有多少图因 var 打包从无帧变带帧；jit 列同窗"落前/落后"时长对比。**一个不受影响或差 ≤3% ⇒ 落 B**；明显变慢 ⇒ 报决策者重新权衡。
  - **A 方案（冻结后）**：`C-1202-93`。方向按决策者补充改为**在 JIT 侧对"出口造元组、调用者只拆分量"的情形做标量替换，不动 SSA 出口形态**。
- 2026-12-03 07:55（协调者） **module-cache 第 3 步的接线分类订正**：`builder.cpp:50`（`Builder::ensureRootGraph()`，`__root__` 为程序共用、在进任何单位之前建）**属程序期**，应走 `programGraphIds()`——`lane-block-hash` 的 smoke 里 `prl.runtime` `SIGABRT` 的原文正是 `Context::graphIds()` 的 GUARD（"GraphId asked for outside a unit …"），反证接线已生效；该行由它改（已批），`lane-enter-shape` 换底时以它那行为准。

- 2026-12-03 07:40（协调者） **四车并批按 `D-1202-463` 落地（人工同层判的一次性例外）**：`merged 4`（`seat/pt 7f7351806ffb` = `d0abf49036`、`seat/t2 b8d5a50114f3` = `f6fe3a0a3b`、`seat/gl c32f5dac6520` = `85922e54a2`、`seat/selfrule 0f29f9b53670` = `06070fb75f`；生成物重生成 `645e8e63d3`、`495343a913`）、`builds 207.1 s`、`total 1323.7 s`、`47 plan(s), 35 red, 22 new`、排除清单空、`[CAP]` 无、`[TREE] clean`。
  - **22 条 new 的两分**：**18 条与尖侧存量同红**（`opt.inline loop_wait_after_inline.non_contiguous_loop.refused`；`trans.cpp agree_with_fvm`、`every_expect_program_links_no_runtime`；`trans.canonical_gir canonical_document_and_equivalence`；`trans.cml print_and_recompile`、`print_then_run_agrees_with_the_origin`；`linear.var_reference order_graph.before_after`、`var_param_jit`、`var_param_reference.an_escaping_var_keeps_its_cell`；`linear.captured_writes order_direct_user.graph`；`linear.order_edges_regions order_edges_regions.gir`；`consistency.new_values new_values.sort_rebinding.graph`；`modules.stdlib_registry registry.purity_declared`；`modules.resources declared_resources`；`runtime.graph_draft_ledger runtime.graph_draft_ledger.never_rises`；`tools.debugger debugger.dap_frames`；`tools.member_init tools.member_init.sweep`；`tools.selfchecks selfchecks.selection_ast_scope`）；**4 条 `exemplars` 属基线范围缺口**（`01_scalar_boundary`、`02_branch_shape_contract`、`05_effect_order`、`08_structured_control_flow`——在干净尖 `2ab0d6ac80` 上单跑同红，`total 8 pass 4 fail 4`）。**枝面新增红 0。判词注明"人工同层判、工具判据未覆盖"。**
  - **工具缺口**：`scripts/merge-batch.mjs` 的 `--red-exit` 只处理构建失败、判据只看 `promotion-127` 与 `02-daily` 两张表 ⇒ 这 22 条不在表里便 `pushed no`。**`D-1202-437` 的同层基线表须在下一批之前落进 merge-batch**（派 `lane-backend-speed`，按"本次读数覆盖的计划清单"对齐尖侧基线，范围不一致时显式标"基线范围缺口"）。
  - **`exemplars` 四条**：开缺陷行 `C-1202-94`，归 `core-ssa` 戊组（`lane-ssa-residue`），先查哪笔弄红、逐条判处置，冻结前清。
