# 计数模式整层基线：Release count 989 红 / Debug counts 46 红

> 用途：C-1216-283/284/285/289（V6a/V6d/V6e 等）与 V7 的**燃尽基线**（D-1221-7）。每落一步用同一 `-GcMode count` 整层重跑，signal 类逐名对，须单调降、V7 收口为 0。
> 来源：C-1216-288 P3 交回（`lane-prl-each`，12-21）。工作包 `D:\Temp\p3-baseline\`（本机临时；本页 + 同目录 TSV 为物证）。

## 读数所在一棵树

- 枝 `lane/C-1216-288-p3`；基 `032796dc5d` = **311 代码态**（`git diff 032796..287182 -- src scripts test/tools` 为空）；尖 `0db3a58b3d`（4 笔：`de8252b124` runner/JS、`2e2d93888d` camel-remote 转发、`5a1177a083` 归因行、`0db3a58b3d` unknown-site 修）。
- 读数不含之后落的 V8-1/C-286/C-200/S4-2/W1/C-294-B；首个 V6/V7 步落定后的读数在当尖起作为续点，与本节逐名对照并注明基差。
- 工具 `-GcMode counts|count` 注入；`0db3` 之前 `unknown-site` 打印 `NaN`（已修）；Debug counts 读数在 `5a1177a083`（`0db3` 前一笔）。

## Release count 整层（989 红）

run `20261221_004553_25836_b255`；reading `0db3a58b3d`；binary built `2026-12-21T00:47:02+08:00`；`[TREE] clean`；`capped:false`。

- `[gc-mode] count | selected=6168 | injected=5654 | excluded=514 (counts-check=3, tool=244, kind=66, sweep=false=8, known_fail=3, build=35, not-run=155) | build=release`
- `[SUMMARY] total: 10197, pass: 5119, fail: 989, skip: 4086, skipped by build: 38, back end not selected: 4029, known failures: 3, timed out: 6 (of 7 first-pass), killed by a signal: 813, re-run: 7, re-run passed: 1`
- 989 对 311 表：**123 仍红；52 not selected（默认 fvm 读数不选其 nvm/jit/prl 副本）；0 旧红转绿；866 新红**。
- 866 新红分类：613 GIR builder SIGABRT（`GenerationalAllocatorWithGC::free` 顶，建图/编译栈，用户程序未跑）；50 NVM SIGSEGV；48 FVM SIGSEGV；38 FVM SIGABRT；28 NVM SIGABRT；6 GC collector/runtime SIGSEGV；5 其它 SIGSEGV；3 GC collector/runtime SIGABRT；2 PRL SIGSEGV；39 exit mismatch；16 output mismatch；7 differential mismatch；4 verification；2 snapshot mismatch；5 timeout。（793 signal + 5 timeout + 68 非 signal = 866）
- 逐名：`2026-12-21-count-mode-release-baseline-reds.tsv`（989 行 + 表头；列 plan, test, in_311, failure_class, stage_group, signal, top_frame, no_scheduler_pass, reason, stack_top3, command）。
- **no-scheduler-pass 271 条（D-1221-13② 已裁）**：271 新红（265 signal、6 非 signal）命令带显式 pass、无调度后端；255 为 GIR builder SIGABRT。**编译期常量也是值、Count 模式下未按计数持有 → 归 V6d 的 compile 部分（D8），并入燃尽主列、记 V6d-compile 名下，不单开卡**；按 TSV `no_scheduler_pass` 列筛（`no_scheduler_pass=1` 即该组）。
- 无 `[gc-attribution]`（count 模式无 counts 报告；不是 0、不适用）。
- 排除账：Release 514（counts-check=3, tool=244, kind=66, sweep=false=8, known_fail=3, build=35, not-run=155）。

## Debug counts 整层（46 红，30 min 上限未跑完）

run `20261220_235543_28620_pd16`；reading `5a1177a083`；binary built `2026-12-21T00:07:19+08:00`；`[TREE] clean`。

- `[gc-mode] counts | selected=6168 | injected=5577 | excluded=591 (kind-count=3, tool=244, kind=66, sweep=false=8, known_fail=3, build=126, not-run=141) | build=debug`
- `[SUMMARY] total: 10197, pass: 3171, fail: 46, skip: 4122, skipped by build: 74, capped: 2858 not run, ..., timed out: 4, killed by a signal: 4`；`[CAP] 30 min`；**非整层绿**，V6/V7 由小计划判。
- 46 红：35 在 311；11 新 = 4 signal（卡 C-1216-296：`runtime.clock_stream/clock_stream.planned_instants.prl`、`trans.cpp/main_after_devirtualize`、`compile.stream/stream.each_filter_over_a_stream.prl`、`compile.join/each_stream_spread.fvm`）+ 4 timeout 边界（`camel_optimize.pass_word`、`pass_word_rules_empty`、`budget_bound.2048`、`each.race_an_error_value_is_a_value.fvm`）+ 3 输出/布局（见下）。0 counts-excluded 红；0 `build=debug` 红。
- 4 signal 无计数复跑（既有 Debug 安装）：clock exit 0（counts 路径触发）；`trans.cpp` 134 `vector<unsigned char>::operator[]`（`ExecPlan::isTailCallAt ← FunctionEmitter::lowerSequenceBody`）；`stream.each_filter` 134 frame.h 未初始化槽 idx=5；`each_stream_spread.fvm` 134 `TypeTraits::as_ptr<ArrayType>` in `startEachValue` → **3/4 无计数也复现，全为真缺陷**。
- 3 输出/布局逐条定性（D-1221-6）：均为**构建敏感测试假设**，非语义缺陷 → 用例改 build-aware（并入 C-1216-296）：`para.handoff/frame.bytes`（Debug `sizeof(Frame)=56` vs Release 48，`rtdata::Object` 的 Debug `debugSite_`/`debugThread_`）；`compile.static_expansion/static_call_recursion`（Debug `ExpressionNestedTooDeep` 448 from `nativeStackNearlyExhausted()` vs Release `FoldCallTooDeep` 128）；`linear.runtime_negative/recursion_depth_limit.nvm`（Debug 965 open calls native stack vs Release 1000）。
- `[gc-attribution] mode=counts tests=6168 injected=5577 tests_with_report=17 tests_without_report=5560 reports=388 clean_reports=87 nonzero_reports=301 build_skipped=128`；`unknown-directory tests=17 reports=301 max_premature=4 max_leak=449272`；site-truncated 34；`unknown-site` 该读数 `NaN`（`0db3` 修）；`0db3` blocks 对照 `unknown-site tests=5 reports=5 max_premature=0 max_leak=39`，单测 20/20。
- 排除账：Debug 591（kind-count=3, tool=244, kind=66, sweep=false=8, known_fail=3, build=126, not-run=141）。

## 小计划对照（均在 `0db3`，`-NoBuild -AllowStaleTool`）

- blocks：Debug unopened 11/11；Debug counts selected 11/injected 7/excluded 4 → 11/11；Release unopened 8 pass/3 build-skip；Release count selected 11/injected 4/excluded 7 → 8 pass/3 skip、无归因。
- `removed.gc_kind`：unopened 1/1；counts selected 1、**injected 0、excluded 1 (`gc-refusal=1`)**、1/1；归因 injected=0 且 `not-observed: no counts report in this run`（不是零）。
- build-skip 名字：Release 38、Debug 128（头 `build=35` / `126` + 2 `tool=node`）。

## 用于燃尽

- 主列 = **全部 signal 类红名**（逐名对 TSV 的 `signal` 列；`no_scheduler_pass=1` 的 271 条记在 **V6d-compile** 名下，不单列）；每步重跑对 311 表 + 本 TSV，旧红允许在，**新增 signal 必须 0**、既有 signal 逐名减、`V7` 收口为 0（或只剩带卡旧红）。
- 311 红表：`internal/reports/2026-12-21-promotion-311-reds.tsv`。