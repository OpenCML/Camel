# feat/ 的两个最大盲区：第一次读数

日期：2026-11-30
尖：`origin/integration = 38829d9ef6ad6d91dda5bf1aad95db07f8e7b664`（`git rev-parse` 原文，`git fetch origin` 之后）
层：`fast`（两个计划都以**plan 文件**为目标跑，单文件跑全量，不受 `--tier` 限制）
机器：宿主 `88zjwei`，树 `/home/zjwei/camel-work/blind-38829`（detached @ 38829d9ef6），`-Jobs 2`
读法：`internal/tools/camel-remote.ps1` 排队，两个计划分开跑

## 为什么读这一份

`feat/` 下有 51 个计划、363 格**永不进快层**。今夜唯一被慢层量过的 `feat/examples` 当场出了 8 条真红，而快层复核会得 `33/33/0`，把人误判成"已修好"。其中最大的两处从没有过任何读数：`feat/linear/fvm_nvm_diff` 与 `feat/tutorial_examples`。

这份读数是它们的**基线**：从这一份起，这 177 格才有"变红了/变绿了"可言。

## 一、`feat/linear/fvm_nvm_diff`

```
[load] 45.81 45.65 41 (1m/5m/15m) before run
[provenance] tip 38829d9ef6ad6d91dda5bf1aad95db07f8e7b664 | binary built 2026-11-30T03:16:35+08:00 | tree /home/zjwei/camel-work/blind-38829 | tier fast | jobs 2
[SUMMARY] total: 109, pass: 109, fail: 0
RUN_EXIT=0
[load] 38.69 43.78 40.61 (1m/5m/15m) after run
[load] WARNING: 1m load 38.69 > 8 -- readings taken now are not comparable to quiet-host readings
```

逐名 `[FAIL]`：**空**。109 格覆盖 `linear.nvm.*`(17)、`linear.byref.*`(10)、`linear.jit.*`(18)、`linear.runtime.*`(10)、`linear.faults.*`(2)、`linear.match.*`(3)、`linear.operators.*`(4)、`linear.subscript.*`(3)、`linear.toplevel_var.*`(5)、`loops.*`(26)，以及 `macro.hof_calls`、`parse.syntax.subscript_forms`、`modules.tensor.var_tensor_reference`、`modules.autodiff.var_through_with_grad`。

## 二、`feat/tutorial_examples`

格数是 **68**，不是台账上的 69；以 `[SUMMARY] total` 为准。

```
[load] 38.69 43.78 40.61 (1m/5m/15m) before run
[provenance] tip 38829d9ef6ad6d91dda5bf1aad95db07f8e7b664 | binary built 2026-11-30T03:17:12+08:00 | tree /home/zjwei/camel-work/blind-38829 | tier fast | jobs 2
[SUMMARY] total: 68, pass: 68, fail: 0
RUN_EXIT=0
[load] 34.61 42.27 40.2 (1m/5m/15m) after run
[load] WARNING: 1m load 34.61 > 8 -- readings taken now are not comparable to quiet-host readings
```

逐名 `[FAIL]`：**空**。

## 三、结论

**178 格（实到 109 + 68 = 177 格）里 0 条红。** 这两块此前从未进过快层，首次读数即全绿；所以"363 格可能是雷"里，**177 格不是雷**，可以先排除。

剩下的 **186 格由当日 `-Tier all`（尖 `6ce0f65dc2`）承担**，不重复跑。

与 pg92 四条逐名比（`probe.editview/editview.sec2_log`、`stated_extents/stated_mean_axis_answered_by_the_engine.nvm`、`transforms/transpose_loop_escape.int_is_a_zero_tangent_space.nvm`、`transforms/transpose_loop_escape.two_values_of_two_kinds.nvm`）：这两个计划里**一条都没有出现 ⇒ 0 新增**；它们属 `feat/extents`、`feat/transforms` 层。

## 四、口径

- `[load]` 两跑都在 34–46 之间，两次都打了 `readings not comparable` ⇒ **耗时不可比**；本页只把 pass/fail 与格数当读数。
- 计划以**文件**为目标 ⇒ 计划文件整份跑，`--tier fast` 不过滤其条目。
- 只读：未修红、未改计划、未写 `known_fail`、未加 `flaky`。探针树 `D:/Temp/blind-38829` 用完即删。