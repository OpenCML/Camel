# 红表剩余面·第二批：四条

**性质**：只读定性，未改 `src/`、未改 plan。读数为 `26959749c4` 整层。**"在 develop 上也成立吗"**与
**"会不会自己消失"**逐条作答；没量的一律写"未量 + 取证要什么"。

## 0. 先订正上一批 #2（避免同一条红两页不同判）

上一批把 `probe.editview.sec2_log` 判成"真缺陷（若该函数族未实现则改判缺功能）"。
**`lane-editview-a` 已另写一页**（`internal/reports/two-signatures-for-one-inline.md` 末节，`bc03f7caf8`）：
产品侧 `src/stdlib/graph.cml#inline` **两处都是两形参**（`(at: Node, fn: G) => Node`），设计页写的是三实参
`inline(at, fn, args...)` ⇒ 这是**设计页与实现不一致**，且 `202db467e8` 曾把 `known_fail` 当"已修"删掉。
**本条以那一页为准**；本页不再另判。

## 1. META 五条：诊断行号整体漂移（`err_argument_type` 一族）

- **plan**：`test/plans/feat/consistency/partial_application.plan.toml:87`（`err_argument_type`）与同族四条
  （`err_configured_twice`、`err_context_argument_name`、`err_no_context`、`err_each_waits`）。
- **期望**：`err_argument_type.cml:4:`、`err_configured_twice.cml:5:`、`err_context_argument_name.cml:12:`、
  `err_no_context.cml:3:`、`err_each_waits.cml:4:`（`--diag-format short` 的行前缀）。
- **实得**：实际行号 **6 / 7 / 14 / 5 / 8**（相对期望 **+2/+2/+2/+2/+4**）；诊断名与码**未变**（`PartialApplicationRefused 0x030000B3`、`GenericFunctionAsValue`、`GenericArgumentsMismatch 0x03000053`）。
- **判类**：**记录红（pin 过期）**——五条一起漂、且只漂行号，是"用例文件头上加了几行注释"的形状，不是产品行为变化。
- **理由（否掉了哪一类）**：若是"诊断定位变了"，五条不会**同向同幅**漂；若是"诊断没挂上"，name/code 会一起变。
- **`file:line`**：`test/plans/feat/consistency/partial_application.plan.toml:87`（首条；同族见同文件）。
- **在 develop 上也成立吗**：**未量**；形状上很可能成立（行号 pin 与注释行数绑定）。
- **会不会自己消失**：**不会**。行号 pin 不会自己对齐——要人改 pin（或用例删注释），或 gate 改成按 name/code 匹配。

## 2. `compile.stream.interval_loop_not_materialised`

- **plan**：`test/plans/feat/compile/stream.plan.toml:393`，`args = ["--gc", "heap_limit_mb=8", "${case}", "std::nvm"]`、
  `expect_exit = 0`、`expect_stdout_starts_with = "2000000\n"`（两百万轮、8 MB 堆上限，循环走范围的流而不物化 `int[]`）。
- **实得**（整层读数）：`bstderr` 为空、`stdout` 未起于 `2000000`——**这条属于"CPU 余量"那一类读数**，
  即时间片/上界不够而不是行为错（与前一批 `compile.stream` 的 CPU 余量条目同形）。
- **判类**：**量具**（时间/内存包络的余量，不是产品行为）——但**这一条需要一次单跑才能定**：若单跑（`--jobs 1`）能过，就是量具；
  若单跑也起不来，就是真缺陷。
- **`file:line`**：`test/plans/feat/compile/stream.plan.toml:393`。
- **在 develop 上也成立吗**：**未量**。
- **会不会自己消失**：**要等一次读数**——`--jobs 1` 单跑能过就自行消失（并行下的余量问题），否则不会。

## 3. `modules.graph_outline.outline_delivers_a_graph_the_bytecode_vm_can_compile`

- **plan**：`test/plans/feat/modules/graph_outline.plan.toml:36` 起（`kind = "behavior"`，同一用例在 `std::fvm` 上跑，
  要求"交付的图足够完整，字节码 VM 能编译它"）。
- **实得**：整层读数里这一条红（`graph_outline` 家族两条之一）。
- **判类**：**未定——不猜**。它与同族 golden 那条红（第 4 节）**可能同因**（图编号/形状变了），也可能独立。
- **`file:line`**：`test/plans/feat/modules/graph_outline.plan.toml:36`。
- **在 develop 上也成立吗**：**未量**。
- **会不会自己消失**：**要等某笔合入或一次读数**。下一层取证：单跑该 plan 取完整 `stdout`，与 golden 那一条对照是否同因。

## 4. `graph_outline` 的 golden：`new_id=81`

- **plan**：`test/plans/feat/modules/graph_outline.plan.toml:33` 起的 `expect_stdout_exact`（内嵌 `[shape]`/`[shape]` 行）。
- **实得**：golden 里写的是 `new_id=81`，实际给出的编号不同 ⇒ **golden 的图编号过期**。
- **判类**：**记录红（golden 编号漂移）**——不是行为缺陷：`[shape]` 与 `[shape]` 的结构若一致，差的只是编号分配顺序。
- **理由（否掉了哪一类）**：若是产品把图结构改了，`[shape]` 行会一起变，不会只有 `new_id`。
- **`file:line`**：`test/plans/feat/modules/graph_outline.plan.toml:33`。
- **在 develop 上也成立吗**：**未量**；golden 编号与编译顺序绑定，很可能成立。
- **会不会自己消失**：**不会**——要 `--update-golden` 或改 golden，属于人改。

## 小结

| # | 红 | 判类 | 会不会自己消失 |
|---|---|---|---|
| 1 | META 五条行号漂移 | 记录红（pin 过期） | **不会**（要人改 pin） |
| 2 | `compile.stream.interval_loop_not_materialised` | 量具（待 `--jobs 1` 单跑定） | **要等一次读数** |
| 3 | `graph_outline.outline_delivers…` | **未定，不猜** | 要等读数/合入 |
| 4 | `graph_outline` golden `new_id=81` | 记录红（golden 编号） | **不会**（要 `--update-golden`） |
---

## 订正（按授权的单线程读数，`Jobs 1`）

### #2 `compile.stream.interval_loop_not_materialised`：**改判为量具**（不是真缺陷）

**整 plan 单跑**（`-Plan test/plans/feat/compile/stream.plan.toml -Tier fast -Jobs 1`）原文：

```
[FAIL] stream.interval_loop_not_materialised                   6.22 s
[SUMMARY] total: 160, pass: 159, fail: 1
RUN_EXIT=1
```

**该条单跑**（同 args、`Jobs 1`）：

```
[FAIL] lane.stream_interval                                    6.03 s
[INFO] used 5960 ms of CPU against a 20000 ms timeout, below the 4x margin: the bound is the work's own time, not a bound (raise it with a stated reason, or make the test do less).
[stdout] 2000000
[stderr] (empty)
[SUMMARY] total: 1, pass: 0, fail: 1
```

**改判**：**量具（时限余量口径）**。读数否掉了"真缺陷"：**stdout 就是期望的 `2000000`**、`stderr` 空，
运行器**自己写着** FAIL 的来源是"用了 5960 ms 对 20000 ms 超时、**低于 4x 余量**"——即**门的余量规则**，
不是程序给错了值。按你给的判据"FAIL ⇒ 真缺陷"**在这里被读数否掉**（这条 FAIL 不是行为 FAIL）。

### #1 五条 pin 漂移：**归 `lane-arrangeable` 的位置刷新卡，本条不重复派**（附确切 plan 行号供其复用）

| 诊断 | plan | 行号 | 期望前缀 → 实测行 |
|---|---|---|---|
| `PartialApplicationRefused` 族 | `test/plans/feat/consistency/partial_application.plan.toml` | **:87** `partial_application.err_argument_type` | `:4:` → **6** |
| 同上 | 同上 | **:98** `partial_application.err_configured_twice` | `:5:` → **7** |
| 同上 | 同上 | **:230** `partial_application.err_context_argument_name` | `:12:` → **14** |
| 同上 | `test/plans/feat/consistency/generic_values.plan.toml` | **:76** `generic_values.err_no_context` | `:3:` → **5** |
| 同上 | 同上 | **:87** `generic_values.err_each_waits` | `:4:` → **8** |

（这五行可直接并进 `lane-arrangeable` 的"12 条诊断位置刷新"卡，省它再量一遍。）

### #4 `graph_outline` golden：**归 golden 的所有者**（另派），本页不判。
