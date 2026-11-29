# 2026-11-29 位置漂移：promotion 91 的 55 条红逐条读数

## 0. 一句话

55 条里 **9 条**是纯位置漂移（A：句子在、报的位置不同，改 needle 即可，`src/` 一行不动）；
另有 **3 条**把位置钉在 `expect_diagnostic_line/column` 上，同一现象（A′）；
**1 条**是真的缺话（B：诊断整个不见了）；
其余 **42 条**与位置无关（C）。
A + A′ 共 **12 条**，与今晚未合枝 `lane/effect-facts-cut-2 @ 7d41f50370` 上已经修的 12 条逐条对上、
逐字相符 ⇒ **这 55 条里已经没有"待修的位置钉子"**。

## 1. 表在哪、判定数据从哪里来

- 红表：`internal/reports/2026-11-29-promotion-91-reds.tsv`，**55 行**（`grep -c ''` = 55），
  提交 `236687f0a3`（分支 `record/promotion-91-ff9271069d19`），对应尖 `ff9271069d19`；它自己的
  record（`2026-11-29-promotion-91.record.json`）为 9988 cases / 9869 pass / **55 fail** / 28 skip / 36 known。
- 那张表只有两列（plan、test），**不带 `[INFO]` 原文**；本地的 gate 状态只落了 `layer-summary.json`
  （9988 条计时，没有失败文字）。所以按派工给的第二条路**补跑**：把 55 条映射到的 **29 个 plan 文件**
  在同一个尖上跑一次，只跑这 29 个，不跑整层。
- 命令原文（29 个 plan 文件由 55 条按 `layer-summary.json` 的 `plan_path` 去重得到）：

```powershell
& "D:\Projects\Camel-wt\merge-seat-2\internal\tools\camel-remote.ps1" `
  -Path "D:\Projects\Camel-wt\merge-seat-2" `
  -Plan @('test/plans/feat/compile/chain.plan.toml', ... 共 29 个 ...) `
  -Tier fast -Jobs 8 -QueueOnTreeLock -NoGpuWatch
```

  第一次带 `-NoBuild` 被拒（`exit 4`：主机上那棵 checkout 的 install 与源不同源），去掉 `-NoBuild`
  让它自己 build（`build 10 s`，该尖在主机上已有暖缓存）。
- **run id：`20261129_103905_52628_i85b`**；provenance 与总结原文：

```
[provenance] tip (dirty: 1 files) | binary built 2026-11-29T10:39:23+08:00 | tree /home/zjwei/camel-work/merge-seat-2 | tier fast | jobs 8
[SUMMARY] total: 6843, pass: 6716, fail: 92, skip: 13, known failures: 22, re-run: 1, re-run passed: 0
```

- `dirty: 1 files` 的那一个是主机 checkout 里本来就有的构建日志：
  `[TREE] 1 path were already uncommitted when this run started, not this run's: .camel-build-ccache.log`；
  本地 `D:\Projects\Camel-wt\merge-seat-2` 在 `ff9271069d`、跑前跑后 `git status --porcelain -uall` 都是空。
- **55/55 全部在失败块里找到**（按 test 名逐条对上）。每块的 `[INFO] full output:` 一行给出该条
  `stdout.txt` / `stderr.txt` 在主机上的落盘目录。
- 副作用要说清：plan 文件是"整文件跑"（`a plan file named as a target runs in full`），所以这一次
  比 fast 层多跑了很多（6843 个 test），除这 55 条外还有 **35 条别的红**（poison 变体、`*_exact`、
  慢层测试等）。**本表只报这 55 条**，那 35 条不进任何一格。

## 2. 计数

| 类 | 含义 | 条数 |
|---|---|---|
| **A** | 失败信息就是 `output does not contain '<…>.cml:<行>:<列>'`，句子在、只是位置不同 | **9** |
| **A′** | 同一现象，但位置钉在 `expect_diagnostic_line` / `expect_diagnostic_column` 上（不是 needle） | **3** |
| **B** | 钉了位置、但**真的缺话**：那条诊断不再出现 | **1** |
| **C** | 不是 `file:line:col` 型（退出码 / 验证脚本 / `*_exact` / 句子 / 读数 …） | **42** |

按派工字面（只认 `does not contain '<…>.cml:行:列>'`）：**A=9、B=1、C=45**（A′ 那 3 条落在 C 里）。
两种口径只差 A′ 这 3 条；单列出来是因为它的修法与 A 完全一样（改一个数字），只是通道是 plan 的专用字段。

## 3. 三列表（55 行）

每一行的"实报位置"取自该 run 的 `[stderr]` 里首条带位置的诊断行；"为什么这么判"引的是同一块的
`[INFO]` 原文（截到 110 字）。出处统一为本页 §1 的 run `20261129_103905_52628_i85b` 与红表行号。

| tsv 行 | test | 钉的 needle（或通道） | 实报位置 | 类 | 为什么这么判 | 已修在未合枝上 |
|---|---|---|---|---|---|---|
| 1 | `sync.pure_call_has_no_edge_to_the_statement_beside_it` | —（非位置："[edges] first apart FUNC"） | —（无诊断输出） | **C** | sentence needles + exit 1 | — |
| 2 | `passes_never_run_json` | —（这一条的失败里没有 needle） | —（无诊断输出） | **C** | verification exited 1 | — |
| 3 | `region_roots.writing_freedom_of_two_writes` | —（非位置："[graph] seed_first same_graph"） | —（无诊断输出） | **C** | sentence needle + exit 1 | — |
| 4 | `stream.interval_loop_not_materialised` | —（这一条的失败里没有 needle） | —（无诊断输出） | **C** | CPU/timeout bound complaint | — |
| 5 | `compositions.grad_vjp_g_zero.fvm` | —（这一条的失败里没有 needle） | grad_vjp_g_zero.cml:40:16 | **C** | autodiff refusal (verification expects 4 values) | — |
| 6 | `compositions.grad_vjp_g_zero.nvm` | —（这一条的失败里没有 needle） | grad_vjp_g_zero.cml:40:16 | **C** | autodiff refusal (verification expects 4 values) | — |
| 7 | `compositions.grad_vmap_f.fvm` | —（这一条的失败里没有 needle） | grad_vmap_f.cml:24:20 | **C** | autodiff refusal (verification expects 3 values) | — |
| 8 | `compositions.grad_vmap_f.nvm` | —（这一条的失败里没有 needle） | grad_vmap_f.cml:24:20 | **C** | autodiff refusal (verification expects 3 values) | — |
| 9 | `new_values.dropped_foreach_lambda` | `dropped_foreach_lambda.cml:12:33` | —（无诊断输出） | **B** | exit 1 -> 0: the UnusedPureResult is not reported at all | — |
| 10 | `examples.case_study.drop_print.fvm` | —（这一条的失败里没有 needle） | edits.cml:90:9 | **C** | exit 0 -> 1, output contains '[Error]' | — |
| 11 | `examples.case_study.drop_print.jit` | —（这一条的失败里没有 needle） | edits.cml:90:9 | **C** | exit 0 -> 1, output contains '[Error]' | — |
| 12 | `examples.case_study.drop_print.nvm` | —（这一条的失败里没有 needle） | edits.cml:90:9 | **C** | exit 0 -> 1, output contains '[Error]' | — |
| 13 | `examples.case_study.drop_print.prl` | —（这一条的失败里没有 needle） | edits.cml:90:9 | **C** | exit 0 -> 1, output contains '[Error]' | — |
| 14 | `02_branch_shape_contract` | —（非位置："exemplars: all checks passed"） | —（无诊断输出） | **C** | sentence needle + exit 1 | — |
| 15 | `05_effect_order` | —（非位置："exemplars: all checks passed"） | —（无诊断输出） | **C** | sentence needle + exit 1 | — |
| 16 | `floatgate.f32_loop_state_cotangent_port.nvm` | —（非位置："loop f32 value=27.0"） | floatgate_f32_loop.cml:28:16 | **C** | three sentence needles | — |
| 17 | `loops.grad_loop_collect` | —（这一条的失败里没有 needle） | —（无诊断输出） | **C** | expect_stdout_exact differs (1 vs 1000) | — |
| 18 | `loops.native_callback.fault` | `native_callback_fault.cml:3:61` | native_callback_fault.cml:6:41 | **A** | position needle, sentence present | `native_callback_fault.cml:3:61 -> 6:41` |
| 19 | `loops.native_callback.fault.scheduler` | `native_callback_fault.cml:3:61` | native_callback_fault.cml:6:41 | **A** | position needle, sentence present | `native_callback_fault.cml:3:61 -> 6:41` |
| 20 | `loops.open_rank_round_iterate_round` | `open_rank_round_iterate_round.cml:12:` | open_rank_round_iterate_round.cml:10:43 | **A** | position needle (line only), sentence present | `open_rank_round_iterate_round.cml:12: -> 10:` |
| 21 | `subscript.step_zero_const` | `expect_diagnostic_line/column: SemanticDiag::SliceStepZero, 0x030001E9, line 8, column 20` | subscript_step_zero_const.cml:8:28 | **A′** | line/column channel: column 20 -> 28 | `column 20 -> 28` |
| 22 | `poison:modules.graph_outline:outline_delivers_the_graph_it_makes` | —（这一条的失败里没有 needle） | —（无诊断输出） | **C** | expect_stdout_exact differs | — |
| 23 | `poison:modules.rename_identity:rename.env_graph_identity` | —（这一条的失败里没有 needle） | —（无诊断输出） | **C** | verification (identity.mjs) exited 1 | — |
| 24 | `fusion_group.profile.none` | —（非位置："fusion group profile: PASS"） | —（无诊断输出） | **C** | sentence needle + output contains 'FAIL' | — |
| 25 | `outline_delivers_a_graph_the_bytecode_vm_can_compile` | —（这一条的失败里没有 needle） | —（无诊断输出） | **C** | expect_stdout_exact differs (new_id) | — |
| 26 | `outline_delivers_the_graph_it_makes` | —（这一条的失败里没有 needle） | —（无诊断输出） | **C** | expect_stdout_exact differs (new_id) | — |
| 27 | `as_refusal.constant_fails.operator` | `expect_diagnostic_line/column: RuntimeDiag::UnhandledError, 0x04000051, line 15, column 13` | as_constant_fails.cml:17:13 | **A′** | line/column channel: line 15 -> 17 | `line 15 -> 17` |
| 28 | `as_refusal.constant_fails.pass` | `expect_diagnostic_line/column: RuntimeDiag::TranslationRefused, 0x0400000B, line 15, column 13` | as_constant_fails.cml:17:13 | **A′** | line/column channel: line 15 -> 17 | `line 15 -> 17` |
| 29 | `rename.env_graph_identity` | —（这一条的失败里没有 needle） | —（无诊断输出） | **C** | verification (identity.mjs) exited 1 | — |
| 30 | `rename.process_graph_identity` | —（这一条的失败里没有 needle） | —（无诊断输出） | **C** | verification (identity.mjs) exited 1 | — |
| 31 | `op_stats.table.fvm` | —（非位置："tensor op stats:"） | —（无诊断输出） | **C** | stderr table needles, nothing printed | — |
| 32 | `op_stats.table.nvm` | —（非位置："tensor op stats:"） | —（无诊断输出） | **C** | stderr table needles, nothing printed | — |
| 33 | `slice_runtime` | `slice_runtime.cml:6:` | slice_runtime.cml:7:19 | **A** | position needle (line only), sentence present | `slice_runtime.cml:6: -> 7:` |
| 34 | `npy_generic_wrapper_mismatch` | `npy_generic_wrapper_mismatch.cml:8:55` | npy_generic_wrapper_mismatch.cml:9:20 | **A** | position needle, sentence present | `npy_generic_wrapper_mismatch.cml:8:55 -> 9:20` |
| 35 | `si_as_fails` | `as_fails.cml:8:15` | as_fails.cml:9:15 | **A** | position needle, sentence present | `as_fails.cml:8:15 -> 9:15` |
| 36 | `si_as_fails_fvm` | `as_fails.cml:8:15` | as_fails.cml:9:15 | **A** | position needle, sentence present | `as_fails.cml:8:15 -> 9:15` |
| 37 | `si_as_fails_jit` | `as_fails.cml:8:15` | as_fails.cml:9:15 | **A** | position needle, sentence present | `as_fails.cml:8:15 -> 9:15` |
| 38 | `si_as_fails_prl` | `as_fails.cml:8:15` | as_fails.cml:9:15 | **A** | position needle, sentence present | `as_fails.cml:8:15 -> 9:15` |
| 39 | `editview.sec2_log` | —（这一条的失败里没有 needle） | sec2_log.cml:6:23 | **C** | compile error, exit 1 | — |
| 40 | `stated_mean_axis_answered_by_the_engine.nvm` | —（非位置："value=2.5 engine dL/dw=[0.25, 0.25, 0.25, 0.25] library dL/dx=[0.25, 0.25, 0.25, 0.25]"） | —（无诊断输出） | **C** | sentence needle; the run errors at :?:? | — |
| 41 | `compile_bench.smoke` | —（这一条的失败里没有 needle） | —（无诊断输出） | **C** | stdout does not start with 'ok compile benchmark' | — |
| 42 | `grammar.files` | —（非位置："manifest check passed"） | —（无诊断输出） | **C** | sentence needle + precondition not met | — |
| 43 | `grammar.tables` | —（非位置："grammar check passed"） | —（无诊断输出） | **C** | sentence needle + precondition not met | — |
| 44 | `macro_body_effect_stage` | —（非位置："effect trace: PASS"） | —（无诊断输出） | **C** | sentence needle + exit 1 | — |
| 45 | `dump_after_each_pass` | —（非位置："pass dump: PASS"） | basic.cml:11:17 | **C** | sentence needle + exit 1 | — |
| 46 | `every_generator_writes_source_the_parser_reads` | —（非位置："SOURCE-SPELLING PASS"） | —（无诊断输出） | **C** | sentence needle + exit 1 | — |
| 47 | `canonical_pairing` | —（非位置："two writings through one greedy fusion are one canonical form: PASS"） | undeclared.cml:7:1 | **C** | three sentence needles + output contains 'FAIL' | — |
| 48 | `cml_var_holding_a_lambda` | —（非位置："((x: int): int => x + 100)(1)"） | —（无诊断输出） | **C** | expression needle, not a position | — |
| 49 | `transpose_loop_escape.int_is_a_zero_tangent_space.nvm` | —（非位置："(1.0)"） | transpose_loop_escape_int.cml:59:28 | **C** | value needles + READING_REFUSAL | — |
| 50 | `transpose_loop_escape.names_the_value_one_read.nvm` | —（非位置："TRANSPOSE function=read_one graph="） | transpose_loop_escape_reads_one.cml:20:16 | **C** | TRANSPOSE needles missing (no-state-port) | — |
| 51 | `transpose_loop_escape.one_value_read_twice_is_one_capture.nvm` | —（非位置："22.0"） | transpose_loop_escape_reads_twice.cml:18:16 | **C** | value needle + verification expects a TRANSPOSE line | — |
| 52 | `transpose_loop_escape.second_state_of_the_same_loop.nvm` | —（非位置："TRANSPOSE function=carried_p graph="） | transpose_loop_state_second.cml:42:16 | **C** | TRANSPOSE needles missing | — |
| 53 | `transpose_loop_escape.two_states_before_the_escape.nvm` | —（非位置："20.0"） | transpose_loop_escape_two_states.cml:47:16 | **C** | value needle | — |
| 54 | `transpose_loop_escape.two_values_of_two_kinds.nvm` | —（非位置："29.0"） | transpose_loop_escape_reads_outer.cml:24:16 | **C** | value needle + verification expects a TRANSPOSE line | — |
| 55 | `transpose_runs_a_loop_rounds_backwards.nvm` | —（非位置："TRANSPOSE function=thrice graph="） | transpose_loop.cml:24:22 | **C** | TRANSPOSE needles missing (no-state-port) | — |

## 4. 与"今晚已修的 11 例"对账：按这张表量到的是 **12**

A + A′ 的 12 条，逐条对应 `lane/effect-facts-cut-2 @ 7d41f50370`（
`test: expected positions refreshed after the code moved, 12 entries, no assertion weakened`，
2026-11-29 10:03）改的 12 个条目，且它的新值与我今天的实报**逐字相同**：

| tsv 行 | test | 那条的钉 | `7d41f50370` 改成 | 今天实报 | 一致 |
|---|---|---|---|---|---|
| 18 | `loops.native_callback.fault` | `native_callback_fault.cml:3:61` | `native_callback_fault.cml:3:61 -> 6:41` | `native_callback_fault.cml:6:41` | ✓ |
| 19 | `loops.native_callback.fault.scheduler` | `native_callback_fault.cml:3:61` | `native_callback_fault.cml:3:61 -> 6:41` | `native_callback_fault.cml:6:41` | ✓ |
| 20 | `loops.open_rank_round_iterate_round` | `open_rank_round_iterate_round.cml:12:` | `open_rank_round_iterate_round.cml:12: -> 10:` | `open_rank_round_iterate_round.cml:10:43` | ✓ |
| 21 | `subscript.step_zero_const` | `SemanticDiag::SliceStepZero, 0x030001E9, line 8, column 20` | `column 20 -> 28` | `subscript_step_zero_const.cml:8:28` | ✓ |
| 27 | `as_refusal.constant_fails.operator` | `RuntimeDiag::UnhandledError, 0x04000051, line 15, column 13` | `line 15 -> 17` | `as_constant_fails.cml:17:13` | ✓ |
| 28 | `as_refusal.constant_fails.pass` | `RuntimeDiag::TranslationRefused, 0x0400000B, line 15, column 13` | `line 15 -> 17` | `as_constant_fails.cml:17:13` | ✓ |
| 33 | `slice_runtime` | `slice_runtime.cml:6:` | `slice_runtime.cml:6: -> 7:` | `slice_runtime.cml:7:19` | ✓ |
| 34 | `npy_generic_wrapper_mismatch` | `npy_generic_wrapper_mismatch.cml:8:55` | `npy_generic_wrapper_mismatch.cml:8:55 -> 9:20` | `npy_generic_wrapper_mismatch.cml:9:20` | ✓ |
| 35 | `si_as_fails` | `as_fails.cml:8:15` | `as_fails.cml:8:15 -> 9:15` | `as_fails.cml:9:15` | ✓ |
| 36 | `si_as_fails_fvm` | `as_fails.cml:8:15` | `as_fails.cml:8:15 -> 9:15` | `as_fails.cml:9:15` | ✓ |
| 37 | `si_as_fails_jit` | `as_fails.cml:8:15` | `as_fails.cml:8:15 -> 9:15` | `as_fails.cml:9:15` | ✓ |
| 38 | `si_as_fails_prl` | `as_fails.cml:8:15` | `as_fails.cml:8:15 -> 9:15` | `as_fails.cml:9:15` | ✓ |

- 同一晚的 `69e7f02483`（10:15，`five more expected positions refreshed, the same reading each`，5 条）
  改的是 `consistency.generic_values`（2 条）与 `consistency.partial_application`（3 条）——
  **这两个 plan 在这 55 条里没有红**，所以那 5 条不在这张表内。
- `8ad6c8a9ff` / `fc56a3bc13`（09:26，onnx 两行 `line 15 -> 17`）与 `7d41f50370` 里那两行是同一处
  改动在不同枝上的同一笔，按表只算一次。
- 我这条枝 `lane/each-region-live @ 1d6d619fda` 又独立把其中 4 条 `as_fails.cml:8:15 -> 9:15` 改了一遍
  （与 `7d41f50370` 同内容、同位置）：合并不冲突，但**是重复的**——对账时不能与 `7d41f50370` 叠加
  （`5 + 4 + 2 = 11` 这种拼法就是把同一处算了两遍的一个例子；按红表逐条数，已修未合的是 **12** 条）。
- 结论：**这 55 条里没有"还没人修的位置钉子"**。真正还能动的是下面两堆。

## 5. 剩下的两堆

### 5.1 B：1 条 —— `new_values.dropped_foreach_lambda`（tsv L9）

- 钉的是 `dropped_foreach_lambda.cml:12:33`，同时还钉 `expect_exit = 1` 与
  `expect_diagnostic_name = "SemanticDiag::UnusedPureResult"`（`line 10, column 9`）。
- 今天的实报（`[INFO]` 原文）：`expected exit 1, got exit 0`、
  `output does not contain 'dropped_foreach_lambda.cml:12:33'`、
  `expected diagnostic SemanticDiag::UnusedPureResult, line 10, column 9` ——**输出里一条诊断都没有**，
  程序正常跑完。
- 所以它不是位置问题：`foreach` 的原地元素函数体最后一句是 `out->append<i>`，按 plan 自己的 desc
  那应当报 UnusedPureResult，今天不报了。要么语义变了（`76dc4b9c4d` 一带改过"原地 lambda 的最后一句
  返回值"），要么诊断丢了——**要决策，不是改钉子**。

### 5.2 C：42 条的成因分布

| 成因 | 条数 | tsv 行 |
|---|---|---|
| 验证脚本 / 身份脚本（`identity.mjs`）退出 1 | 4 | 2, 23, 29, 30 |
| `expect_stdout_exact` 与实报不同 | 4 | 17, 22, 25, 26 |
| 退出码或句子内容不符（缺那句话 / 输出里出现 `[Error]` / 出现 `FAIL`） | 18 | 1, 3, 10, 11, 12, 13, 14, 15, 16, 24, 40, 41, 42, 43, 44, 45, 46, 47 |
| 本该打印到 stderr 的表整块没出现 | 2 | 31, 32 |
| 编译期拒绝（`No matching function found for argument types`） | 1 | 39 |
| 值与读数不匹配（transpose 一族 + 一条打印表达式） | 8 | 48, 49, 50, 51, 52, 53, 54, 55 |
| autodiff 拒绝（`cannot differentiate through this call`） | 4 | 5, 6, 7, 8 |
| CPU/超时门（`below the 4x margin`） | 1 | 4 |

这 42 条一条都不属于"位置漂移"：它们的失败信息里没有 `output does not contain '<…>.cml:行:列>'`
（失败块里根本没有 needle，或者 needle 是句子/读数/表达式）。

## 6. 没改什么

- 没有改任何 plan（含这 55 条涉及的 29 个 plan）、没有改任何 `src/`、没有碰
  `src/kernel/diagnostics/registry.tsv`、`messages/*`、`examples.tsv`。
- 只在 `internal/reports/` 里新增本页与并排的 `2026-11-29-position-drift-across-promotion-91.tsv`
  （55 行 + 表头，机器可读版），并重生成 `README.md` 索引。
- 本地 `git status --porcelain -uall` 空。
