# fannkuch 不结束：默认路径给错行为（现象与机制名）

**一句**：`test/cases/consistency/new_values/fannkuch_v1_original.cml` 在**默认降低**上，`n=2`、`n=3`、`n=4` 都**不结束**。它不是慢 —— 同一块里对一个数组元素的写和读没接上，读拿到的是写之前的值，于是循环条件永远成立。

本页只记**现象、机制名、影响**；**修法不在本页**（见末节）。

## 现象：三个尺寸、三个来源，都不终止

| 尺寸 | 读数（原文） | 出处 |
|---|---|---|
| `n=2` | `[FAIL] fannkuch_n2.default timed out on the first pass and again on re-run (load 44.43 54.02 55.56 (1m/5m/15m))`<br>`[SUMMARY] total: 1, pass: 0, fail: 1, timed out: 1, re-run: 1, re-run passed: 0` | 本页自己的读数：树 `dc-base @ 2fdd5e7b38`（= `origin/integration`），`[provenance] tip (dirty: 1 files) \| binary built 2026-11-30T05:41:02+08:00 \| tree /home/zjwei/camel-work/dc-base`；那 1 个 dirty 文件是**未提交的临时探针计划**（`test/plans/probe/_tmp_fannkuch_n2.plan.toml`，只一条 `--arg n=2 std::nvm`、`timeout_ms = 60000`） |
| `n=3` | `[FAIL] branch_join.fannkuch_n3.legacy timed out on the first pass and again on re-run (load 40.52 55.33 67.54)` | 宿主 run `60152-20261130050656`，`tip 5f67efd4bb (dirty: 1 files)`，树 `/home/zjwei/camel-work/review-1127`（`lane-arrangeable` 交回；探针条目的超时上限 240 s） |
| `n=4` | `[FAIL] branch_join.fannkuch_n4.legacy timed out on the first pass and again on re-run (load 55.60 58.77 66.35)` | 同上 |

另有 **11-27 的旧读数**（用例自己的头注释，`fannkuch_v1_original.cml:12-13` 原文）：「`--arg n=2`、`--arg n=3` 和 `--arg n=4` 各跑了 8 s 不结束」。

**两条共同点**：都是**首跑与重跑都超时**（不是一次抖动），且 `load` 都在 40–70 之间 ⇒ 不是负载把大尺寸顶掉的那种读数。

## 机制名：一个名字、一条沿革

- 现名 **`DEFECT-nested-loop-array-write-read-stale`**。机制在 `fannkuch_v1_original.cml:6-10` 写着：一个块里先写 `count[rr]`、再读 `count[rr]`，**读看到的是写之前的值** —— 「对 `var` 或数组元素的赋值，SSA 版本没接上」。
- 旧名 `DEFECT-loop-condition-stale-outer-var` **已作废、不留别名**（`fannkuch_v1_original.cml:2-4`）。同一处 `:9-10` 还写明**循环携带的条件不是机制**：反证是旁边的 `loop_carried_counter.cml` 正常打印 `i = 5`。
- 一处**过时的旁证**：`test/plans/probe/ssa-path-write/fannkuch.plan.toml:9-12`（在 `lane-arrangeable` 的树上，未进 `origin/integration`）仍把这条写成旧名。**以用例头为准**；那个计划只是借它说明「`n=7` 是复现件写的尺寸」。

## 影响

- **默认路径给错行为**：读者拿不到 `Pfannkuchen(n)`，程序不终止 —— 与「静默错数」同级，因为它连"错数"都还没到，先卡住。
- `fannkuch` 在 **RQ1 矩阵**里（`benchmarks/classic/fannkuch` 一族）：这一条不绿，矩阵上那一格就一直是"超时"，而不是"算得慢"。

## 不写修法

修法在 **`task-541`**（`lane-arrangeable` 在做，走 SSA 降低那条刀）。本页只负责把现象、名字与影响钉住。