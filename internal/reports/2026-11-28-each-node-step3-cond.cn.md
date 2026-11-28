# EACH 节点：第 3 步的前半（`if` 是一个区域，`Keep` 保留本轮结果）

工作树 `perf`，分支 `lane/each-node`，父提交 `848b8ef9763124ca31747171ce07cf16be502084`
（`origin/integration` = `ba89b4fc91bf052ef484a32dbd467b2ceb6c1bbc`，ahead 6 / behind 0）。

计划页 `the each-node cut` 第 3 步是"推导式降成 `EACH`"。这一步有一个前置
问题必须先在模型上定下来：`[e for x in xs if c]` 的那个 `if` 在图上是**什么**。本笔定下并落地它，
推导式本身的下降（GCT/GIR、图基线更换、后端收窄）是第 3 步的后半，另成一笔。

口径两处，都不是我自定的：

- 设计页 `docs/design/repetition/README.cn.md` 第 31–37 行：EACH 是迭代空间 + 体 + 汇合；
  "**按位置保留**：留下条件为真的那几轮的结果，保持原来的顺序，对应带 `if` 的推导式。"
- 负责人裁定（分叉一）：给 EACH 一个**条件区域**，`Keep` 追加的是**本轮结果**，不是被迭代的元素。

## 做了什么

- **区域种类**（`graph.h`、`graph_view.h`、`regionkind.cpp`、`graph.cpp`、
  `facts/control_regions.cpp|h`、`runtime/control_regions.h`）：新增 `GCRegionKind::EachCond = 7`
  与视图侧 `RegionKind::EachCond = 5`。它是控制区域（`isControl`）、有归属节点（`control` 判定）、
  进 `ControlRegionTree`（`tree.eachConds`、`eachCondOf`、`any()`）。`Dead` 的编号没动，图模块
  `RegionKind` 枚举按声明顺序插在 `EachBody` 之后。
- **两个适配器**（`gc_graph_view.cpp`、`draft_view.cpp`）：`regionsOwnedBy` 对 `Each` 先给条件、
  后给体——顺序就是一轮里两者跑的顺序；`regionKind` 映射补上 `EachCond`。
- **两条既有规则认它**：`branch_arms.cpp` 的读规则（EACH 读自己条件区域里的端口与结果，同它读
  体区域；`describeControl` 也会说"the condition of EACH"）；`resources.cpp` 的"EACH 里写共享
  资源被拒"把**条件区域**一并算进去（条件每轮都跑，规则一字未变，只是读在第二个区域上）。
- **计划的表**（`exec_plan.cpp`、`exec_plan.h`）：EACH 的 `hasCond` 取自条件区域（不再恒为
  false），新增 `condPortCount`——一轮要绑多少个条件 port。EACH 的 with 输入随之变成
  `{本轮结果, 条件判定, round port}`（无条件时仍是 `{结果, round port}`），这正是
  `buildLoopTables` 已有的 `results.size() == (hasCond ? 3 : 2)`。
- **布局**（`graph_runtime_support.cpp`）：EACH 那一块里，条件区域的节点排在体区域**之前**
  （一轮先跑 `if`、再跑体），两块仍是一个不间断区间、以节点收尾。
- **驱动**（`loop_frame.h`）：
  - `bindEachRound(frame, loop, round, first, count)`：把一轮的元素与轮号写到 `loop.slots[first..]`。
    EACH 没有 state，条件 port 不能像 LOOP 那样由 state 绑（`bindLoopState`），只能每轮现绑：
    `loopBegin` 绑第 0 轮，`loopEnd` 绑下一轮（一轮之后从条件处恢复，`loopBegin` 不会再跑）。
  - `loopTest`：EACH 的体 port 从 `condPortCount` 起；条件不成立的轮**跳过体**、返回 true 让解释器
    跳到收尾节点，轮号**不动**（跳一轮，不是停）。条件不成立的轮连体里的算都不跑——`e` 只在
    `c` 成立处求值。
  - `loopEnd`：条件不成立的轮不汇合；条件成立才 `joinEachRound`；然后推进轮号、绑下一轮的条件 port。
  - `joinEachRound` 的 `Keep`：`appendSlot(result)`——**本轮结果**。设计页那句话的直译，`filter`
    只是 `e = x` 的特例。
- **三个写出方**（`gir.cpp`、`gir_canonical.cpp`、`graphviz.cpp`）：`each_cond` / "each condition"。
- **用例**（`test::each_node`、`test/plans/feat/opt/each_node.plan.toml`）：按裁定重写。数组仍
  `[1,2,3,4]`；`Position` 的体算 `element * 2`（`[2,4,6,8]`）；`Keep` 的体**也**算 `element * 2`，
  另加一个 `EachCond` 区域算 `element > 2`——两个汇合的区别在"哪一轮留下"，不在"这一轮算什么"。
  期望值因此从 `[3, 4]` 改成 `[6, 8]`：留下的正是无条件轮的**结果**。计划行也加了 `cond=`，
  并钉住条件区域的边界（`body=[12,15)`）。

## 读数（stdout 原文）

`camel test/cases/smoke/core/prl_scheduler.cml test::each_node std::nvm`：

```
EACH_SELFTEST collect=4 keep=10 space=2 printed=9,18
EACH_COMMIT accepted
EACH_PLAN 0 join=1 cond=0 iterates=1 round=6 body=[3,6)
EACH_PLAN 1 join=2 cond=1 iterates=1 round=15 body=[12,15)
EACH_JGIR           "kind": "EACH", |           "label": "EACH", |           "kind": "EACH", |           "label": "EACH", |           "kind": "each_body", |           "kind": "each_body", |           "kind": "each_cond",
EACH_CANONICAL           "kind": "EACH", |           "kind": "EACH", |           "kind": "each_body", |           "kind": "each_body", |           "kind": "each_cond",
EACH_DOT     N0F [label="EACH", type="EACH", value_type="i32[]"]; |     N12 [label="EACH", type="EACH", value_type="i32[]"];
EACH_WRITE body=1 write=19 position=8360
EACH_REFUSED node 19 of graph '__root__' (:io/println), in the body of an EACH of graph '__root__', writes (write console): the rounds of an EACH have no order against each other, so this one access is the same access in every round and no data edge, sync edge, order edge or region's GATE input could make one round wait for another -- the body may read a shared resource but not write it position=1 at=test/cases/smoke/core/prl_scheduler.cml:8:0 code=
EACH_RESULT documents=ok refused=yes position=yes diag=no
[2, 4, 6, 8]
[6, 8]
prl_scheduler a=25 b=36 sum=61
```

三处读数各管一件事：

| 处 | 读数 | 它证明什么 |
|---|---|---|
| 布局 | `EACH_PLAN 1 join=2 cond=1 … body=[12,15)` | 第 2 个重复有条件区域；条件 + 体是一个区间 `[12, 15)`，以节点收尾（`round=15`） |
| 计划 | `join=2 cond=1` 与 `join=1 cond=0` 同框 | 有 `if` 的重复 `hasCond=1`，没有的仍是 0：老形态没被新区域带偏 |
| `nvm` | `[2, 4, 6, 8]` / `[6, 8]` | 按位置收集不变；按位置保留留下的是**本轮结果**（3·2、4·2），不是元素（3、4） |

`each_cond` 出现在 JGIR 与规范形里，说明区域真的进了图、并且被两个写出方认得；`EACH_RESULT
documents=ok` 是同一件事的合并说法。

## 判据

| 判据 | 读数 |
|---|---|
| ① 旧例 + 新例都 `[PASS]` | `opt.each_node` 三条全 `[PASS]`：`node_body_and_documents`（文档含 `each_body` 与 `each_cond`）、`both_joins_run_on_nvm`（上面的读数）、`body_write_is_refused_with_position`（第 1 步那条拒绝，一字未改仍成立） |
| ② 三处布局 / 计划 / `nvm` 读数 | 见上表，原文见上一节 |
| ③ 没有新红 | 四层一起跑：`feat/opt` + `feat/linear` + `feat/para` + `feat/trans` = 2591 条：**2572 pass / 15 fail / 2 skip**，`known failures: 2`。15 条红名逐条在 `internal/reports/2026-11-28-promotion-90-reds.tsv` 里（`linear.subscript subscript.step_zero_const`、`linear.loops` 四条、`linear.canonical_pairing`、`linear.loop_wait_after_inline` 两条、`trans` 四条、`opt` 两条、`linear.fold_cast`、`linear.order_edge_on_a_pure_node_is_refused`）⇒ **0 new reds by name** |
| ④ 构建 | `BUILD_EXIT=0`（整建 750.7 s，`internal/tools/camel-remote.ps1`），`RUN_EXIT=1` 只因基线红 |

四层读数与第 2 步交回时的分层读数逐条相同：`feat/linear` 884 → 875 / 5 / 2，`feat/para` 103 → 103，
`feat/opt` 1499 → 1493 / 6，`feat/trans` 105 → 101 / 4。

## 踩到的一个真问题（记下来，别再踩）

给枚举加一个变体，**有一处是按值索引的字符串数组**：`src/stdlib/std/gir/json/gir.cpp:290` 的
`kRegionKinds[]` 用 `static_cast<size_t>(region.kind)` 直接下标。加了 `EachCond = 7` 而数组只有 7 项，
下标越界读到空指针，`nlohmann::json` 构造 `std::string` 时抛 "basic_string: construction from
null is not valid"，三条测试全部变成"pass 内部错误"——**没有任何一条指向那段数组**。用
`gdb -ex "break std::__throw_logic_error" -ex run -ex bt` 才落到
`dumpJsonRuntimeGraph` → `gir.cpp`。加区域种类时，`git grep -n '"each_body"'` 与
`git grep -n 'kRegionKinds'` 要各跑一遍：按键查表的地方不会因为漏项而编译失败。

## 没做 / 留给后面的

- **推导式本身的下降**（`GCT::NodeKind::EACH` 的 `makeEach`、`visitComprehension` 不再调
  `filter`+`map`、`Builder::visitEachNode` 建两个区域）：第 3 步的后半，下一笔。
- **图基线更换与后端收窄**：也属第 3 步后半（分叉二：新 golden `comprehension_graph_each.dot`，
  `graph_written_out` 留旧图；`comprehension.values` 暂时收窄到 `nvm`，`fvm`/`jit` 第 4 步、
  `prl` 第 5 步认得 EACH 后恢复）。**本笔没有收窄任何基线**：本笔没碰推导式的产物。
- **`diag=no`**：拒绝仍是抛出的 `RuntimeFault`，没有进诊断容器；作为单独一笔的待办，没混进这里。
- **`fvm` / `jit` / `prl` 还没有 `Each` 分支**（第 4、5 步）；本用例只在 `nvm` 上跑。

## 交回

- 一笔，`HEAD` = `lane/each-node`，base = `origin/integration` 的尖端。
- `BUILD_EXIT=0`；`dirty 0`；四层 0 new reds；`check-doc-links --citations` 由绿色计划运行带上。
## 补记：四条 `opt::` 命令在 payload 修前后的对照（2026-11-29）

`opt::fold` / `opt::inline` / `opt::cse` / `opt::dce` 这四个 Camel 侧改写 pass 会读节点"程序能看见
的 kind"（`graph.kind`）。EACH 是图模型里的一等 kind（`GCNodeKind::Each`），但 `graph.kind` 的
kind 表里少了它，于是这四个 pass 在任何由推导式下降成 EACH 的形状上直接抛
`Invalid argument of 'graph.kind': the node has no kind a program shows`。补表之后（kind 表这一笔，
`5a0cde2b92`），这层错误消失；**其余三族的红与它无关，同根于另一处缺陷**：空 EACH payload 让
`GCGraph::nodePayloadBytes` 与 `spaceForm` 读出错的值（天文数字的轮数），已由
`lane/each-fannkuch-payload`（`2b9ca9e779`）在 `nodePayloadBytes` 里补 `case GCNodeKind::Each` 修掉。

命令形状（**`each` 是 `--comprehension` 的取值，写在目标文件之前，不是 pass、也不是源码语法**）：

```
camel --comprehension each benchmarks/classic/fannkuch/main.cml <pass> std::fvm
```

| pass | payload 修之前（有 kind 表补丁） | payload 修之后（有 kind 表补丁） |
|---|---|---|
| `opt::fold` | FAIL：`std::fvm` 报 `an allocation of 1043925009.2 MB does not fit` | **PASS**（exit 0） |
| `opt::inline` | FAIL：`main.cml:38:23` "a value with no dimension has no first dimension to iterate over" | **PASS**（exit 0） |
| `opt::cse` | FAIL：同上 `main.cml:38:23` | **PASS**（exit 0） |
| `opt::dce` | PASS（exit 0） | PASS（exit 0） |

读数：`4 / 4` 通过、零 `graph.kind` 报错（`faaedbec4d` 上的树上，四条命令各一次）。kind 表这一笔
只承担"不再报 `graph.kind`"这一层；那三条的 payload 死因由 `2b9ca9e779` 修掉，`feat/compile` 的
13 条既有红在"退两行重建"与"含两行重建"两侧逐名一致（`2763 / 2744 / 13 / known 6`）。

### 推送过程：integration 的到达规则

这一页第一次送 integration 时被挡了两次，两次都是**钩子**挡的，不是权限或网络：

1. 直线推一笔文档提交（`HEAD:integration`，一个父）被拒：
   `refusing to push <sha> to refs/heads/integration: … is a lane commit that went straight …
   every arrival is a merge`。⇒ **每次到达都必须是合并提交**（`git merge --no-ff`）。
2. 换成合并提交后又被拒：`merge(s) without a Lane-Reading trailer`。⇒ **合并正文必须带
   `Lane-Reading:` trailer**；只改文档的合并写 **`Lane-Reading: docs-only`**。

**这是 integration 的到达规则，不是本次特例**：文档、报告、任何只改文字的提交都走同一条路
（`merge --no-ff` + `Lane-Reading:`），不要用 fast-forward 直线推。
