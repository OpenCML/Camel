# 不写 --devices 且落到主机时报一次警告

## 2026-11-30T14:07+08:00 决策者：阶段

立项，当前阶段：开发。负责人 2026-11-30 定，设计原则 13.4 放置一条。

## 2026-11-30T14:18+08:00 协调者：原则 13.4 已改，落码与文档同步派给 misc

不写 `--devices` 时首选 0 号卡、无可用卡由主机跑、**第一次落主机警告一次并写明原因**（没有设备 / 驱动或运行时编译库加载失败），不悄悄回退；写了 `--devices` 是要求、缺了是错误。整枝（含文档）已随 `78c3799d09` 进尖。落码位置：`ProbeOutcome == Unavailable` 且 `#gpu` 作用域、每轮一次；两条用例（无卡机器上的警告原文 + `--devices cpu` 下不报）；同步 `docs/cli.md`、`cli.cn.md`、tiles README；不改 `capability.cpp` 默认逻辑。

## 2026-11-30T19:40+08:00 读数：`devices-warning` 换底完成（新尖 `12e772f788`）

起枝基底跟到 `origin/integration`（`40486930f6` → `8830edaa0a` → `2a3ae8004f`），`git rebase origin/integration` 无冲突；旧尖 `061edbdd3b` 打 `tmp-dw-pre-rebase` 防丢。
4 笔：`gate: a run without --devices that falls back says so once, and says why`、`docs, tests: the device is named by its ordinal…`、`gate: account for CAMEL_TIME in the environment-switch ledger`、`docs, stdlib: the @example machinery reads the lines under a tag…`（9 笔 `@example` 中间态压成 1 笔，压前后树一致）。
自查：`diff --stat origin/integration..HEAD` = **23 个文件、全是自己那组**；区间**无别人的路径**；`status` 0；**无 `record:`/`gen:` 提交**。
```
tiles 计划（-Tier fast, jobs 16）: total 90, pass 84, fail 0, skip 6, wall 4.0 s
  [PASS] devices.fallback_warns_once / [PASS] devices.cpu_selection_is_silent
--changed（-ChangedBase 尖, -Tier fast）: total 3208, pass 3196, fail 3, skip 8, known 1
  红 1/2: transpose_loop_escape.two_values_of_two_kinds.nvm / .int_is_a_zero_tangent_space.nvm   ← pg96 逐字同名
  红 3:   frontend.ast_record_changed   ← 工具拒绝，不是红
```
**裁定（我）：`frontend.ast_record_changed` 按环境限制记账，不算新增红、不重跑。** 原文两行：
```
[check-ast-hashes] --base 2a3ae8004f…: this checkout has no ref 2a3ae8004f… (git rev-parse --verify --quiet answered nothing)
[check-ast-hashes] refusing: a run that did not read the tree has no stale count to report      exit 2
```
根因：宿主车道 checkout 只有 `FETCH_HEAD 40486930f` 与 `HEAD~1 203620cb6`，解不出基底；本枝未改 `scripts/check-ast-hashes.mjs`（`git log origin/integration..HEAD -- scripts/check-ast-hashes.mjs` 空）。**正确读数在合并位/晋级那边取（那里有完整 ref）**；装车时 `ast_record` 若红，那才按新红处理。
⇒ **新增红 0**；`one_device_named_missing` 仍 SKIP（构建机 8 卡全占）。新尖已记队列（排 `exit-fork-handoff`、`prl-stats-param` 之后）。
