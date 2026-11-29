# slow 层红表（feat）：788 条 slow 用例第一次被读完，57 条红 → 新尖重取 36 条红

**旧读数：尖 = `2d82c98bf0`，2026-11-29 13:06–13:55（+08:00）；新读数：尖 = `42f7605f82`，2026-11-29 14:39–14:56（+08:00）。**
两套读数各有一节、各带自己的 run 与 `[provenance]`：本文件下面的 (a)/(b)/(c) 是**旧尖**那一次，
"新尖重取"一节是**新尖**那一次（`total 788 / pass 740 / fail 36`，run `20261129_143913_74240_nyfs`）。
旧读数之后 integration 又前进过（`19e74db13a`、`f0688723d8` 等 batch99/100 的合并位），那些中间尖未重取；
**`42f7605f82` 这一个尖已重取，且它就是本节成文时的 `origin/integration`。**

## 为什么有这张表

快速层的红表（`2026-11-29-red-triage-26959749c4.cn.md`，那份 55 行）只统计 `tier=fast` 的读数：
`test_timings` 一万条量级、**每一条都是 `fast`**。slow 级的用例在计划里写着 `tier = "slow"`，
快速层**结构上**选不到它们 —— 所以 **slow 层今天不是"没红"，是"没人看"**：788 条 slow 用例从来不在任何红表里。
这一页把它们读完一遍，红的都写上名字，供派工。

## 读数（4 批，全部 `tip 2d82c98bf0`、`tier slow`、`jobs 1`、`[TREE] clean`）

| 批 | run id | 目标 | `[SUMMARY]` | wall | `[load]` 原文 |
|---|---|---|---|---|---|
| A | `20261129_130640_61124_kqof` | parse, trans, compile, tools, gate, para, bindings + exemplars/docs_links 整文件 | total 126 / pass 94 / fail 23 / skip 8 / known 1 | 769 s | `[load] 143.43 64.28 33.78 (1m/5m/15m) before run` → `111.07 137.87 98.34 after` |
| B | `20261129_132212_90852_1b26` | modules + mm | total 181 / pass 171 / fail 6 / skip 3 / known 1 / re-run 1 | ~18 min | `resnetbn… timed out … (load 67.62 55.84 66.56 (1m/5m/15m))` |
| C | `20261129_131807_86312_stz7` | opt + consistency | total 286 / pass 259 / fail 27 | 135 s | `[load] 160.43 148.36 97.15 before` → `72.68 113.75 94.97 after` |
| D | `20261129_135516_61208_ypmm` | linear | total 225 / pass 223 / fail 2 | 24 s | `[load] 33.71 38.1 45.23 before` → `28.68 36.46 44.42 after` |

`[provenance] tip 2d82c98bf037cad6806f9bf16a5ba53ee42d9599 | binary built 2026-11-29T12:48:17+08:00 | tree /home/zjwei/camel-work/merge-seat-2 | tier slow | jobs 1`（四批一致）；
`[TREE] clean: … 0 before, 0 after`（A/C/D 原话；B 的原话在 `run.json`：`revision 2d82c98bf0`、`dirty=false`、`tier=slow`、`jobs=1`）。
四处都带 `[load] WARNING: 1m load … > 8 -- readings taken now are not comparable to quiet-host readings` —— 宿主整晚 load 33–160，**预算类红要按这条读**。

## 清单（跑之前算的）

`node test/tools/run-tests.mjs test/plans/feat --tier slow --list-cases`：**788 条 slow 用例 / 89 个 plan 文件**。
按目录：`linear 225`（`fvm_nvm_diff` 218）、`consistency 148`（`attempt` 105）、`opt 138`（`algebra` 84）、`mm 116`、
`modules 65`（`onnx` 26）、`tools 44`、`compile 24`、`trans 15`、`docs_links 4`、`gate 3`、`parse 3`、`bindings 1`、`exemplars 1`、`para 1`。

`gate.plan_inventory` 自己的账（它今天正红）：`slow layer: 80 named plan file(s) … 3189 test entries in them
(2375 fast, 812 slow, 2 milestone, 0 debug); **55 slow test(s) in files the list does not name**` —— 见下面的一节。

## 新尖重取：57 → 36（尖 `42f7605f82`，2026-11-29 14:39–14:56）

整层一次跑完，不再推算。**这一节替代"57 → 40 为推算值"那句**；下面的 (a)/(b)/(c) 各节是**旧读数**（尖 `2d82c98bf0`），保持原样。

| 项 | 读数 |
|---|---|
| 尖 | `42f7605f82b130be5c6d0fe3ceea1db01e05139a`（`origin/integration`；本页这一节起于这个尖） |
| run | `20261129_143913_74240_nyfs` |
| `[SUMMARY]` | **total 788 / pass 740 / fail 36 / skip 11 / known 1 / re-run 1（re-run passed 0）** |
| `[provenance]` | `tip 42f7605f82b130be5c6d0fe3ceea1db01e05139a \| binary built 2026-11-29T14:40:07+08:00 \| tree /home/zjwei/camel-work/bang-suffix \| tier slow \| jobs 8` |
| `[TREE]` | `clean: the run left nothing under the checkout (git status --porcelain -u normal: 0 before, 0 after, 1002 directories watched)` |
| wall | `969.5 s, jobs: 8` |
| `[load]` | `44.65 34.36 30.62 (1m/5m/15m) before` → `39.69 47.82 46.45 after`，带 `WARNING: 1m load 39.69 > 8 -- readings taken now are not comparable to quiet-host readings` |
| 层 | `--tier slow --list-cases` = 789 行；runner 选到 **788** 条（与旧读数同） |

**36 = 27 内容 + 8 记录 + 1 预算**（旧 57 = 42 + 14 + 1）。逐名、首句、四类标注在 `.tsv` 的 `retake-content/retake-record/retake-budget` 节；旧行一条未动。

### 逐名差：消失 23 / 新增 2 / 仍红 34

**消失 23 条**（旧有今无，每条都有落笔）：

| 旧条目 | 条数 | 谁清的 |
|---|---|---|
| `consistency.attempt/*` | 17 | `62bd3c6d92`（`attempt.plan.toml` 148/148 全绿） |
| `opt.inline_use` / `inline_keeps_stdout.{write,inline,twice_write,twice_inline}` | 4 | `03fd4e66d4`（console 成为单一环境资源，3.3/9.5；`drop` 那一行没修，仍在红） |
| `modules.import_audit` / `import.audit` | 1 | `03fd4e66d4`（模块表 30→31；9.8 之后探针不再声明返回类型） |
| `compile.unused_values` / `unused_values.help_let_sync_is_not_a_program` | 1 | `03fd4e66d4`（诊断在 stderr，旧期望读的是 stdout；3.9） |

另有两条**旧表本就不计数**的行（`known-passes` `exemplars/08_structured_control_flow`、`fast` `exemplars/02_branch_shape_contract`）：
它们是旧读数"整文件"跑出来的 fast 层附加项；这次是纯 `--tier slow`，两例都在层外，也不进 36。

**新增 2 条**（今有旧无；旧尖上两例的记录都在 `pass/` 下，即真回归）：

1. `trans.cpp/every_expect_program_links_no_runtime` —— **为什么新增**：用例与量具在 `2d82c98bf0..42f7605f82` 之间**一处没改**
   （`git diff --stat` 空），但 `test/cases/trans/cpp/fn_result_dropped.cml:14:9` 今天被语义规则拒绝：
   `The result of '*' is not used, and '*' changes nothing: it returns a new value; use the result ('let ys = ...') or drop i…`；
   于是 `std::cpp did not write a program`，基线比对报 `1 extra, 0 gone`。该用例自己的注释写的是"设计原则 3.9：`void` 位置的返回值被丢弃"——
   **诊断与 3.9 直接冲突**，未分诊；候选落笔是 `8a4eb936bf`（把两个此前没人调用的检查接上），**未证实**。
2. `modules.stdlib_registry/registry.docs_complete` —— **为什么新增**：它断言 `scripts/stdlib-reference.mjs --verify-docs` 的计数
   与 plan 里记录的一致；今天脚本报 `the examples: 638 written in the modules, 634 a program of their own, 607 compile, 27 do not`，
   与记录不符。根因与 `docs.snippets_compile` 同族（stdlib 文档例子不编译），**记录面**，不另分诊。

**仍红 34 条**，按面：调试器 5、优化 5、转译 5（`trans.cpp` 3 + `trans.cml` 2）、工具 4、ONNX 4、编译 3、闸门 3、
运行时/线性 2、编码/登记 1（`registry.docs_complete`）、模块面 1、文档 1、一致性 1（`runner.backend_matrix`）、状态/检查点 1、运行器 1。
其中三处**已定**：`print_and_recompile`（打印器忠实于图，9.8 迁移的跟随红，页 `1bf996f54d`）、
`docs.snippets_compile`（4 处不编译片段，已修 `4ddca35c4b`，未合）、`load_class.tree`（已修 `3504670bdf`，未合）。

## (a) 内容真红（42 条）

2026-11-29 后续：本节 17 条（`consistency.attempt/*`）已由 `62bd3c6d92` 清掉（`attempt.plan.toml` 148/148 全绿）。
**整层已在尖 `42f7605f82` 上重取过一次（见上面"新尖重取"一节）：57 → 36 是那一次的真读数（run `20261129_143913_74240_nyfs`），
旧的"57 → 40 为推算值"一句作废。**

| plan / 测试 | `[FAIL]` 首句原文（截断标 …） | 定性 | 层 | 归属面 |
|---|---|---|---|---|
| `consistency.attempt` / `attempt.not_isolated.fault_outside.{nvm,fvm,jit,prl}`（4） | `expected diagnostic RuntimeDiag::DivisionByZero, line 7, column 38`；实测 `-1` | 真缺陷 | slow | 运行时/一致性面 |
| `consistency.attempt` / `attempt.not_isolated.fault_in_argument.{nvm,fvm,jit,prl}`（4） | `expected diagnostic RuntimeDiag::DivisionByZero, line 11, column 31`；实测 `20` | 真缺陷 | slow | 运行时/一致性面 |
| `consistency.attempt` / `attempt.resources.fault.{nvm,fvm,jit,prl}`（4） | `verification exited 1 ⏐ verification output: Error: "acquire a\nuse a\nacquire b\n…"`（顺序不符） | 真缺陷 | slow | 运行时/一致性面 |
| `consistency.attempt` / `attempt.bad_calls` | `verification exited 1 ⏐ Error: no diagnostic at line 12` | 真缺陷 | slow | 运行时/一致性面 |
| `consistency.attempt` / `attempt.bad_call.argument` | `expected diagnostic SemanticDiag::ArgumentsMismatch, line 9, column 27` | 真缺陷 | slow | 运行时/一致性面 |
| `consistency.attempt` / `attempt.translate.cpp` | `output does not contain 'rt::attempt<double>(depth, at_10_12, tagged0, x)'` | 真缺陷 | slow | 运行时/一致性面 |
| `consistency.attempt` / `attempt.refuse.onnx` | `expected diagnostic RuntimeDiag::TranslationRefused, line 10, column 12` | 真缺陷 | slow | 运行时/一致性面 |
| `consistency.attempt` / `attempt.refuse.grad` | `expected diagnostic RuntimeDiag::RuntimeError, line 13` | 真缺陷 | slow | 运行时/一致性面 |
| `tools.debugger` / `debugger.dap_session` | `stdout does not start with "ok "`；`expected "10\n"` | 真缺陷 | slow | 调试器面 |
| `tools.debugger` / `debugger.dap_stepping` | `stdout does not start with "ok "`；`expected "6\n10\n"` | 真缺陷 | slow | 调试器面 |
| `tools.debugger` / `debugger.dap_frames` | `stdout does not start with "ok "`；`expected "14\n"` | 真缺陷 | slow | 调试器面 |
| `tools.debugger` / `debugger.dap_protocol` | `stdout does not start with "ok "`；`expected "10\n"` | 真缺陷 | slow | 调试器面 |
| `tools.debugger` / `debugger.dap_fusion_group` | `stdout does not start with "ok "`；`actual 0` | 真缺陷 | slow | 调试器面 |
| `trans.cpp` / `agree_with_fvm` | `…scalars.cml --arg …: differs: exit fvm 0, cpp 0; line 2, column 1: fvm '4', cpp '<end>'` | 真缺陷 | slow | cpp 后端面 |
| `trans.cpp` / `every_fault_program_says_what_fvm_says` | `fault programs: 52 … 48 92.3% same` | 真缺陷 | slow | cpp 后端面 |
| `trans.cml` / `print_then_run_agrees_with_the_origin` | `stdout does not contain 'ROUNDTRIP cases=7 identical=7 differs=0'`；`line 5 before: ""` | 真缺陷 | slow | 打印面 |
| `compile.collections` / `collfuzz.quick` | `0 of 128 runs agree with the reference (8 programs x 16 configurations)` | 真缺陷 | slow | 编译/后端面 |
| `compile.diag_fixes` / `fixes_apply` | `stdout does not contain 'diagnostic fixes proof: checks passed'`（`ok leading-zero-09: applying it removes the diagnostic` 之后断） | 真缺陷 | slow | 诊断工具面 |
| `compile.type_identity` / `type_identity.corpus` | `FAIL int[] and int[?] are one type, but the graph says the opposite` | 真缺陷 | slow | 类型面 |
| `tools.member_init` / `tools.member_init.sweep` | `check-member-init: src/kernel/include/camel/runtime/loop.h:171 size_t stateCount_` | 真缺陷 | slow | 运行时面 |
| `tools.arrangeable` / `facts.arrangeable_every_operator_answers` | `ARRANGEABLE_SKIPPED test/cases/compile/generic_explicit_mixed.cml refused` | 真缺陷 | slow | 图/事实面 |
| `tools.autodiff_migration_ledger` / `…ratchet` | `stdout does not contain '[LEDGER-CHECK] ok: every case the record names still passes'` | 真缺陷 | slow | autodiff 面 |
| `feat.tools.exit_reporting` / `runner.exit_reporting_names_the_signal` | `stdout does not contain 'PASS'`（明细 `ok a signal kill never says null`） | 真缺陷 | slow | 运行器面 |
| `gate.conformance` / `conformance_matrix` | `case 'same_resource_order_call', fvm: expected exit 123, stdout "1\n2\n3\n", actual exit 0` | 真缺陷 | slow | 编译/一致性面 |
| `gate.plan_inventory` | `stdout does not contain 'plan files, every one of them has a destination'`；明细 = 16 problems / 55 条 UNKNOWN | 真缺陷（元层账本，见下节） | slow | 测试计划层（决策者） |
| `gate.case_ledger` | 同一份 inventory 输出的另一半（16 problems） | 真缺陷（元层账本，见下节） | slow | 测试计划层（决策者） |
| `modules.checkpoints` / `native_state_checkpoints` | `AssertionError … { kind: IOError, message: …/camel-checkpoint-…/fail… }` | 真缺陷 | slow | 模块面 |
| `modules.onnx` / `export_loop_for` | `[Error]: … ExportUnsupported: operator ':range/to_range' has no ONNX lowering at opset 17 …` | 真缺陷（出口能力缺口：ONNX 有 `Range`，表里没写） | slow | ONNX 导出车道 |
| `modules.onnx` / `ort_core_slice` | `negAll: export failed: has failed must be opened before the program ends … 0x04000051` | 真缺陷 | slow | ONNX/核心切片面 |
| `opt.control` / `control.pipeline_contract` | `stdout does not contain 'Control construction, rewrites, branch protection and linear chain: PASS'` | 真缺陷 | slow | 优化面 |
| `opt.gate_value` / `covered_value.graph.true` | `verification exited 1 ⏐ verification output: Error: return completion lost` | 真缺陷 | slow | 优化/验证面 |
| `opt.gate_value` / `covered_value.graph.false` | 同上 | 真缺陷 | slow | 优化/验证面 |
| `opt.effects_kept` / `pass_written.inventory.nvm` | `stdout does not contain '[FAMILY] :enum/tag cases=6 nodes=6'` | 真缺陷 | slow | 优化面 |

## (b) 量具 / 记录红（14 条）

**量具 = 读数本身坏了（脚本崩、断言读错流、临时文件），记录红 = 期望值过期。两类都不该派"修引擎"的工。**

| plan / 测试 | `[FAIL]` 首句原文 | 定性 | 层 | 归属面 |
|---|---|---|---|---|
| `compile.unused_values` / `unused_values.help_let_sync_is_not_a_program` | 诊断其实打出来了：stderr `[Error]: Unexpected 'sync'; expected an expression.`，用例只读 stdout | 量具（断言读错流） | slow | 测试计划层 |
| `trans.cml` / `print_and_recompile` | stderr `Traceback … test/cases/trans/cml_contract.py:376` | 量具（用例脚本自己崩；Debug 层已记红，Release 不该红） | slow | 测试计划层 |
| `tools.load_class` / `load_class.tree` | `WARN docs.ai_reference:…stale_region names docs/reference/cases/stale.md, which is not a checked-in file` | 量具（检查时临时文件已不在） | slow | 测试计划层 |
| `consistency.runner` / `runner.backend_matrix` | `stdout does not contain 'runner self-test ok'`；日志 `[known_fail gate] missing-owner=refused…` | 量具（自检输出对不上） | slow | 测试计划层 |
| `linear.var_reference` / `var_pipelines` | `program p0 [default]: exit 1; 0 of 15 lines; stderr: "… a list whose items have no ',' between them, a bracket that is not closed …"` | 量具（sweep 生成的 p0 过不了 parser） | slow | linear 面 |
| `linear.backend_differential` / `backend_differential.tree` | `TypeError [ERR_INVALID_ARG_TYPE]: The "paths[1]" argument must be of type string. Received undefined … at selectPrograms` | 量具（脚本自己的 bug） | slow | linear 面 |
| `modules.import_audit` / `import.audit` | `stdout does not contain 'import.audit modules=30 a=0 b=2 c=28'`；实测 `modules=31 … c=29` | 记录红（多了一个模块，期望串没跟） | slow | 模块面 |
| `opt.inline_use` / `inline_keeps_stdout.write.nvm` | `stdout does not contain 'INLINE_USE kinds=1 stdout (write)=4'`；实测 `console (write)=4` | 记录红（效果标签 `stdout`→`console`） | slow | 测试计划层 |
| `opt.inline_use` / `inline_keeps_stdout.inline.nvm` | 同上 | 记录红 | slow | 测试计划层 |
| `opt.inline_use` / `inline_keeps_stdout.twice_write.nvm` | `… 'INLINE_USE kinds=1 stdout (write)=6'`；实测 `console (write)=6` | 记录红 | slow | 测试计划层 |
| `opt.inline_use` / `inline_keeps_stdout.twice_inline.nvm` | 同上 | 记录红 | slow | 测试计划层 |
| `opt.inline_use` / `inline_keeps_stdout.drop.nvm` | `expected exit 0, got exit 1`；`INLINE_USE_DROP erased=3` | 记录红 | slow | 测试计划层 |
| `modules.onnx` / `pass_export_equals_export_model` | `export_fold.cml: export_model run failed: … No value was given for the parameter 'input' of 'main'.` | 记录红（`pass_export.py:97` × `export_fold.cml:24`，C7 `44daab0065` 之后没跟） | slow | 测试计划层 |
| `docs.links` / `docs.snippets_compile` | `src/stdlib/onnx.cml:114: a semantic error -- let y = 3.0->run<model: m>` | 记录红（文档片段过期） | slow | 文档面 |

## (c) 超预算（1 条）

| plan / 测试 | `[FAIL]` 首句原文 | 定性 | 层 | 归属面 |
|---|---|---|---|---|
| `modules.onnx` / `resnetbn_train_step_export` | `timed out on the first pass, failed again on re-run (load 67.62 55.84 66.56 (1m/5m/15m))`；`262 s cpu of 199.00 s budget` | 超预算 | slow | 运行器/合并位 |

**它不是"超时"，是"活变多了"**：同一条用例的导出图从 1125 nodes 长到 **6205 nodes（5.5×）**，
199 s 的预算还是按旧图定的 —— 所以这一条要么调预算，要么查那 5.5× 从哪来，**不是"机器慢"。**

## `[KNOWN] 却通过`（单列，按运行器规矩也算一次红）

| plan / 测试 | 原文 | 定性 | 层 | 归属面 |
|---|---|---|---|---|
| `exemplars` / `08_structured_control_flow` | `[KNOWN] exemplars/08_structured_control_flow: passes "08_structured_control_flow"` | 记录红（known 标记过期：known 的用例通过了，按运行器规矩这也算红——`A known failure that fails is reported and counted apart … One that passes fails the run`） | slow（该标记本身） | 测试计划层 |

## UNKNOWN 的 55 条（给决策者的元层账）

`gate.plan_inventory` 原文：`slow layer: 80 named plan file(s), 80 read, 3189 test entries in them
(2375 fast, 812 slow, 2 milestone, 0 debug); 55 slow test(s) in files the list does not name`，并逐个点名：

| 计划文件 | slow 条数 | 我这轮的结果 |
|---|---|---|
| `compile/enum.plan.toml` | 1 | 绿 |
| `consistency/faults.plan.toml` | 4 | 绿 |
| `consistency/faults_optimized.plan.toml` | 4 | 绿 |
| `consistency/new_values.plan.toml` | 6 | 绿 |
| `mm/gc.plan.toml` | 24 | 绿 |
| `modules/json_value.plan.toml` | 4 | 绿 |
| `modules/stdlib_values.plan.toml` | 1 | 绿 |
| `opt/screens.plan.toml` | 1 | 绿 |
| `opt/splice_place.plan.toml` | 4 | 绿 |
| `para/core.plan.toml` | 1 | 绿 |
| `tools/cli_removed_options.plan.toml` | 1 | 绿 |
| `tools/member_init.plan.toml` | 1 | **红：`tools.member_init.sweep`**（见 (a)） |
| `tools/plan_refs_sweep.plan.toml` | 1 | 绿 |
| `perf/merge_sort_pure.plan.toml` | 2 | **没跑**（perf 不在本批范围） |

**跑到的 53 条：52 绿、1 红。** 这一节的用途是：`gate.plan_inventory` 与 `gate.case_ledger` 为什么红 ——
它们红是因为**这 55 条 slow 用例不在"整层清单"里，所以"UNKNOWN, not green"**，
而不是因为它们自己的代码坏了。**修 gate 的工和修 slow 红的工是两回事。**

## 边界与交代

- **fast 层不计入这 57**：`exemplars/02_branch_shape_contract` 也红了（`dump` 金标 `agir` 标签变化），
  但 `exemplars` 计划是 `tier="fast"`，我是因为**点名整个计划文件**才跑到它。**fast 层同族记录红仍在**，记一句。
- **不落修、没改 golden、没动 plan、没构建**：4 批全是 `-NoBuild`，复用 12:48:17 的安装。
- **事故声明（"锁还会咬人"）**：这轮有**两次孤儿 run** 占住 `merge-seat-2` 的检查锁（我杀掉本地任务后，远端 run 没退，
  锁一直挂在宿主上），两次都用 `camel-remote -Cancel` 清理；**清第二次锁时误杀了我自己排队中的 linear 批**，
  之后重跑才得到 D（`20261129_135516_61208_ypmm`）。另有一次读数因 `dirty: 1` 无 sha 判作废并重跑 —— 本轮无此问题。

## 表尾

**"slow 层今天不是没红，是没人看"** —— 788 条 slow 用例第一次被读完，57 条红有名有姓。
**但"层不在红表里"这件事本身还在**：`gate.plan_inventory` 早已算出 55 条 slow 在 14 个未命名计划里 = `UNKNOWN, not green`，
**而它自己也红着** —— 这张页不是补一张表，是把"读数缺口"的账本摊开：**没有读数的层，和没有检查的生成物，是同一件事。**

机器可读的同内容：[2026-11-29-slow-layer-reds-feat.tsv](2026-11-29-slow-layer-reds-feat.tsv)