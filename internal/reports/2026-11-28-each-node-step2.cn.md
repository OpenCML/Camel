# EACH 节点：第 2 步（两种汇合在 `nvm` 上成立）

工作树 `perf`，分支 `lane/each-node`，父提交 `bbf0366490ea4e744e1593522af5761bb2dfb5b5`。
计划页 `internal/plans/2026-11-28-each-node.cn.md` 第 2 步；决策者口径：给 `ExecLoop` 加
`join`（`Loop`/`Position`/`Keep`）与"值是数组本身、不是 state+数组"的标记，**不新增** `ExecEach`。

> **后续改动（2026-11-29）**：第 3 步的前半重写了本步 `Keep` 的用例与规则——`Keep` 追加的是
> **本轮结果**，不是被迭代的元素。本页记录的 `EACH_PLAN 1 … body=[9,12)`、`[3, 4]`、
> `printed=9,15`、`write=16` 都是重写**之前**的读数；现状见
> [`2026-11-28-each-node-step3-cond.cn.md`](2026-11-28-each-node-step3-cond.cn.md)。

## 做了什么

- **模型**（`exec_plan.h`）：`ExecLoop::Join`（`Loop=0`、`Position=1`、`Keep=2`）与
  `join`、`indexPortSlot`。`Loop` 保持原义：`join` 之外每个成员的含义一字未改（判据 ② 就是这一条）。
- **计划的表**（`exec_plan.cpp`）：`buildLoopTables` 按 `ViewKind::Each` 收 EACH，找它的
  `EachBody` 区域，`stateCount=0`、`hasCond=false`、`iterates=true`、`iterableForm=Array`、
  `join` 取自节点的 payload；body 的第二个 port 记为 `indexPortSlot`；`planStateComponents` 不问 EACH。
- **布局**（`graph_runtime_support.cpp`）：`computeExecutionOrder` 里 EACH 与 LOOP 一样是"一整块"——
  体内节点读的外部值、以及 round port，都排在体区间**之前**，体区间以节点收尾。
  这一条是必需的：LOOP 早有这样的分支，EACH 没有时 round port 落在体区间里，计划直接
  "not one contiguous range" 拒绝。
- **驱动**（`loop_frame.h`）：`startEachValue`（第 0 轮、`requireFirstDimension`、按 join 造数组：
  `Position` 是 `size()` 长、`Keep` 是 0 长）、`joinEachRound`（`Position` 把本轮结果写进第 `round`
  格；`Keep` 在本轮判定为真时把本轮元素 append 进去）。
- **`nvm`**（`nodevm.cpp`）：`GCNodeKind::Each` 像 `Loop` 一样按 `hasLoopRegions` 检查，
  每轮一个计划事件；节点自己的行在 `stepLoops` 的节点位置应用（`runNode` 排除 `Each`）。
- **两个适配器**（`gc_graph_view.cpp`、`draft_view.cpp`）：`regionsOwnedBy` 认 `Each`，返回它拥有的
  那个 `EachBody`。缺了它，`nvm` 报 "an EACH node is not a region of its graph"。
- **控制区域树**（`facts/control_regions.cpp|h`、`runtime/control_regions.h`）：`EachBody` 是控制区域
  （`isControl` 加它、`eaches` 表、`any()` 认它、新增 `eachBodyOf`）。缺了它，体内的节点
  `controlOf` 为 0，体区间永远是空的——Begin/Test/End 全落在节点自己位置上，体一轮也没跑
  （这正是先前 `[0, 0, 0, 0]` / `[]` 的来历）。
- **两条既有规则认 EACH**：`branch_arms.cpp` 的读规则（EACH 可以读自己体区域里的端口与结果，同
  LOOP 读它的 parts）；`draft_regions.cpp` 的 `inheritRegion`（读者是 EACH 时不把它拖进自己拥有的区域，
  同 JOIN/LOOP）。
- **测试**（`test::each_node`、`test/plans/feat/opt/each_node.plan.toml`）：一个数组 `[1,2,3,4]`，
  两个 join 各一个体（`Position` 体算 `element*2`，`Keep` 体判定 `element>2`），
  `std::nvm` 上两条都跑；拒绝阶段仍照第 1 步。

## 读数（`std::nvm`，stdout 原文）

```
EACH_PLAN 0 join=1 iterates=1 round=6 body=[3,6)
EACH_PLAN 1 join=2 iterates=1 round=12 body=[9,12)
EACH_JGIR           "kind": "EACH", |           "label": "EACH", |           "kind": "EACH", |           "label": "EACH", |           "kind": "each_body", |           "kind": "each_body",
EACH_CANONICAL           "kind": "EACH", |           "kind": "each_body", |           "kind": "each_body"
EACH_DOT     N0F [label="EACH", type="EACH", value_type="i32[]"]; |     N12 [label="EACH", type="EACH", value_type="i32[]"];
EACH_WRITE body=1 write=16 position=8360
EACH_REFUSED node 16 of graph '__root__' (:io/println), in the body of an EACH of graph '__root__', writes (write console): the rounds of an EACH have no order against each other, ... -- the body may read a shared resource but not write it position=1 at=test/cases/smoke/core/prl_scheduler.cml:8:0 code=
EACH_RESULT documents=ok refused=yes position=yes diag=no
[2, 4, 6, 8]
[3, 4]
prl_scheduler a=25 b=36 sum=61
```

`body=[3,6)` / `[9,12)` 不是空的：一轮真的跑过体里的三个节点（元素 port、index port、体算子）。
`[2, 4, 6, 8]` 是 `Position` 汇合（`map(xs, x -> x*2)`），`[3, 4]` 是 `Keep` 汇合
（`filter(xs, x -> x > 2)`）。

## 判据

| 判据 | 读数 |
|---|---|
| ① 两种汇合在 `nvm` 上都对 | 上面两行数组；`opt.each_node` 三条测试全 `[PASS]` |
| ② `LOOP` 未变（`feat/linear`+`feat/para` 整层 vs 129 行表） | 换底后分层跑：`feat/linear` 884 条 875 pass / 5 fail / 2 skip，`feat/para` 103 条 103 pass / 0 fail，**5 条全在基线**（`linear.subscript subscript.step_zero_const`；`linear.loops loops.native_callback.fault`、`…fault.scheduler`、`…open_rank_round_iterate_round`、`…grad_loop_collect`）⇒ 0 new reds by name |
| ③ `feat/opt` + `feat/trans` 0 new reds | `feat/opt` 1499 条：1493 pass / 6 fail，6 条全在基线 ⇒ 0 new；`feat/trans` 105 条：101 pass / 4 fail，4 条全在基线（`trans.pass_dump dump_after_each_pass`、`trans.effect_trace macro_body_effect_stage`、`trans.source_spelling every_generator_writes_source_the_parser_reads`、`trans.spelling canonical_pairing`）⇒ 0 new |
| ④ `BUILD_EXIT=0`、`dirty 0`、新 sha | 见下"交回" |

三次计划运行里两次 `RUN_EXIT=1`：红的全是基线里的名字，没有任何新红。`check-doc-links --citations`
三次都 `exit 0`。

换底（rebase 到 `origin/integration` 尖端）之后重跑，**红名集合一字未变**：`feat/linear` 与
`feat/para` 加起来仍是那 5 条（`feat/linear` 884 + `feat/para` 103 = 换底前的 987），`feat/opt`
仍是那 6 条，`feat/trans` 仍是那 4 条。

## 没做 / 留给后面的步

- `docs/design/repetition/README.cn.md` 与计划页的"四种汇合"是决策者的，**一字未动**；这里只实现
  两种（`Position`/`Keep`）。
- `std::fvm`、`std::prl` 仍只有各自的 `Loop` 分支、没有 `Each`：在本用例上未跑（第 3 步的
  "理解式降到一个 EACH"与第 5 步之后再说）。
- `diag=no` 已照实记：拒绝来自抛出的 `RuntimeFault`，`rtmDiags()->count()` 没有增加；"拒绝应当
  进诊断容器"作为第 2 步之后单独一笔的待办，没混进本步。

## 交回

- `BUILD_EXIT=0`（换底后的整建 60.2 s，`camel-remote.ps1`）
- `dirty 0`
- 换底后的 `HEAD` = `lane/each-node`，base = `origin/integration` 的尖端；五笔在它之上、它已全在底下
  （`git rev-list --left-right --count origin/integration...HEAD` = `0 5`）