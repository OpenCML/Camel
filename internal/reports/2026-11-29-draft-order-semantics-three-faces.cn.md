# 草稿的顺序由谁决定：今晚撞了三次的同一个语义面

> 面级证据页。三处读数都是今晚已有的，正文照抄出处，不重新取证；这一页**不选路、不改代码**。
> 写给下一轮"谁能一次修对"的人：三处如果分开修，第三、第四次还会撞在同一句话上。

## 0. 一句话

**同一份草稿里，"顺序"是一个被 builder 记录下来的语义事实**，它有三个读者：顺序边、区域出口的类型、草稿查询（`nodes`）。
规范顺序是另一份**派生**的答案，只用于比较，不能当作文档自身的顺序。三次撞的都是这句话。

## ① 草稿的节点是查询读到的节点（`717ebc3f2e`）

**提交**：`717ebc3f2e`「graph: a draft's nodes are the nodes the queries read, so `region_of` reads the draft's own regions」。

**规则的原话**（`src/stdlib/graph.cml:97-99`，`nodes` 的文档）：

```
/// A draft has no canonical order -- its places are the order its nodes were made in, and the
/// commit replaces them -- so a draft answers its own order, and `id` of one of its nodes is
/// refused rather than answered with a number that says nothing.
```

**两个查询是两件事**：`src/stdlib/graph.cml:83` `export func graphs_of::<F>(f: F) => Graph[] when is_function::<F>()`
（要**函数值**，答已提交图的规范顺序）与 `src/stdlib/graph.cml:107` `export func graphs(d: Graph) => Graph[]`
（要**草稿**，答草稿里的图）。

**失效的那条用例**：`test/cases/trans/spelling/greedy.cml:29` 的导入表写的是 `graphs_of`，
正文 `:129` 与 `:140` 调的却是 `graphs(d)`，而 `d` 是 `:128` 的 `open(f)`（返回 `Draft<F>`）——
导入行被 `717ebc3f2e` 改了，正文没跟，于是第一个错是 `Unresolved reference: 'graphs'`。

**前提失效，而不是改名遗漏**（证据页 `internal/reports/2026-11-29-greedy-canonical-pairing-real-red.cn.md`，`50a9389976`）：
把导入换回 `graphs` 后能编译、能跑，用例自己的两条断言仍红（run `20261129_100328_70512_nm4i`，照抄）：

```
multiplications before the pass: 4
multiplications after the pass: 4
canonical by nodes     a=f49582b3… b=f2f5e7d7… same_graph=False
canonical by creation  a=f49582b3… b=f2f5e7d7… same_graph=False
FAIL: the two writings are two canonical forms after greedy::fuse: the transform read an order that depends on how the program was written
FAIL: the pass fused nothing (4 -> 4 multiplications), so the reading is vacuous: the greedy pairing found no pair of equal products in the canonical order
```

**这一处的错在读哪一层**：用例把 `nodes(d)` 当成规范顺序，而草稿只答**创建次序**；规范顺序在已提交图上（`graphs_of(f)`）。

## ② 草稿的一次读是对它所依赖顺序的陈述（`8ddef50ef7`）

**提交**：`8ddef50ef7`「graph: a read of a draft is a statement of the order it depends on」，四个文件，+42/−4。

**尖端上的形状**（`origin/integration` = `ff9271069d`，本组件里 `8ddef50ef7` 是其祖先；本地 `integration` 落后 892 笔，不含它）：

- `src/compile/src/gir/builder_helpers.h:753` `inline bool nodeTakesAnOrder(node_handle_t node)`，`:784`
  `if (camel::facts::operatorHasResourceAccesses(id)) { return true; }` —— 声明了资源访问的算子**一律取顺序边**，
  再退回"不可自由排列才取边"（`return !camel::facts::operatorArrangeable(id).all();`）。提交说明里那句：
  「A node that declares an access takes an order edge whatever `pure` says: a read is a dependency on the last
  write of that resource and may not be moved across it」。
- `src/compile/src/gir/builder_resources.cpp:1264` `orderEffectsOnOneResourceIn`，`:1411-1415`：`declaresAccesses`
  （`nodeKindOf == Oper && operIdOf != kNoOper && OperatorTable::instance().declaresAccesses(operIdOf)`），
  `if ((!isEffectNode(graph, node) && !declaresAccesses) || !nodeTakesAnOrder(node)) continue;`
  —— 纯查询过去因为 `isEffectNode` 答"否"而没有边，于是读可以跑到 `commit` 之后。
- 新事实：`src/kernel/facts/facts.cpp:1615` `bool operatorHasResourceAccesses(OperId)`，`;1624`
  `return table.declaresAccesses(oper) && !table.accessList(oper).empty();`；声明在
  `src/kernel/facts/include/camel/facts/arrangeable.h:109`。文档里那句：「Whether a resource may be *written* is a
  different answer … this one only says the node declares an access.」

**同一处、另一套**（`lane/editview-block`，我核到的是"两个形状"，不是"两句话"）：

- `lane/editview-block:src/kernel/facts/include/camel/facts/arrangeable.h:150` `struct OrderBearingTerms`
  —— 四个词 `standsForItsRegion`、`freelyArrangeable`、`takesItsOperandAsItsType`、`operatorKnown`；
  `:163` `inline bool orderBearingNode(const OrderBearingTerms &)`
  `= terms.operatorKnown && (terms.standsForItsRegion || terms.takesItsOperandAsItsType || !terms.freelyArrangeable)`。
  它的注释说要给**三个问者**一个答案（builder、计划 `runtime/graph.cpp` 的 `takesNoOrder`、封印 `graph_edges.cpp`
  的 `EdgeChecker::checkOrderEdges`）。
- 该枝上的读者：`lane/editview-block:src/kernel/runtime/graph.cpp:1087`（填 `OrderBearingTerms`）、`:1106`
  `return !camel::facts::orderBearingNode(terms);`；`graph_edges.cpp:1080`、`:1093` 同形；
  `graph_encode.cpp:320`、`consistency.h:54` 只是指向它的注释。
- **两套的差**在**访问项**：四词结构里没有"声明了资源访问"这个词，`freelyArrangeable` 对"读一个只读资源"是**真**，
  于是按四词结构，一次纯读**不取**顺序边；而尖端 `nodeTakesAnOrder` 的 `operatorHasResourceAccesses` 恰恰让它取。
  这不是笔误，是同一句话的两种分词。
- 尖端自己也**还没归一**：计划与封印侧答的是第三个形状 ——
  `origin/integration:src/kernel/runtime/graph.cpp:1054` `takesNoOrder`、`graph_edges.cpp:1079`
  `return camel::facts::nodeIsFreelyArrangeable(graph, ref) && !nodeStandsForItsRegion(graph, ref);`
  —— 没有访问项，也没有"可能出故障"。所以今天这三个问者（builder / 计划 / 封印）各有各的答案。
- **裁定**（Lead 已下，本页只记）：**以尖端为准**。

## ③ 区域出口的类型跟最后一条写走（`region_roots.writing_freedom_of_two_writes`）

**读数**（`test/plans/feat/compile/region_roots.plan.toml:207` 的 `region_roots.writing_freedom_of_two_writes`，
`:212` `args = [..., "--group", "region_write"]`，`:214` `expect_stdout_contains = ["expect=same-graph", "[graph] seed_first same_graph"]`；
两份写法 `write_order_print_first.cml` / `write_order_seed_first.cml`）：计划钉的是"两份写法同一张图"，实际是 `differs`。

- `test/tools/writing-freedom.mjs` 读 `differs`，`shape:` 指名（`c58f86e874` 之后）：
  `GATE type=void` 对 `GATE type=string`、入口图 `CALL type=void` 对 `type=string`、
  函数节点 `DATA {"graph":"g1","k":"func"} type=func(exit=void)` 对 `type=func(exit=string)`。
- 同一对用项目自己的结构读法：`test/tools/same_graph.py` 答 `false`，`the node and edge relation is not one`，
  差集里两份各一条 `- 1 x GATE : void` / `+ 1 x GATE : string`。
- 两根文档解出来的节点只在三个地方不同：`GATE`、入口图的 `CALL`、`DATA func` 的类型；`void` 与 `string`
  的差别是"区域出口取**最后一条写**的类型"（`println` 返 `string`、`seed` 返 `void`），交换两条写就换了图。
- **量具曾经把这条判绿**：`c9ece8b9c4` 让 `nodeContentKey` 只重编号 `inputs` 而弃掉 `type`，于是读成 `same_graph`；
  发现后 revert（`81bc608241`），再补全（`c58f86e874`，`id`/`inputs`/`type`/`callee`/`value.graph` 五处一律按内容读）。
  今天这条红**仍红**，且报告能指名。

## ④ 它们是不是同一个语义面

**是。** 用我自己的读数说：三处都在回答"一份草稿里，顺序是什么、谁能读它"，而且答案必须是同一个：

1. ① 说顺序**不是**规范顺序 —— 草稿的位次是创建次序，`id` 对一个草稿节点**拒答**（`graph.cml:97-99`）而不是
   答一个"什么也不说的数"。规范顺序是已提交图的派生答案，只用于比较（`graphs_of`）。
2. ② 说顺序**是**语义事实 —— 一次读把"我在程序里写在哪"固定进图里（顺序边），纯度答不了这个问题
   （`builder_helpers.h:784` 的早返回 + `builder_resources.cpp:1411`），因为"读是依赖，不是效应"。
3. ③ 说**还有第三个读者**在从这份记录里取值 —— 区域出口的类型取"最后一条写"，于是两条写法两张图。

三者是同一句话的三个方向：**同一个记录的顺序，一个不许当规范顺序用（①），一个规定它必须存在（②），
一个已经在读它并因此让两条写法分家（③）。** 分开修会各修一半：改用例（①）、改顺序边（②）、改区域出口定型（③）——
而它们共享"顺序只有一个来源、只有一处能定义它"这件事。

**但要把一条边界写清**：③ 里"区域出口的类型由写序决定"本身**是不是缺陷**，这一页不裁也不该裁。
若区域规则要求"两条写法一张图"，③ 就是症状；若区域的出口本来就该是"最后一条写的值"，那 ③ 不是症状，而是
"用例规则与语言规则冲突"，归决策者。今晚的读数只能确定：**它确实在从这份记录里读顺序**，这一点与 ①② 同面。

## ⑤ 一个修法面：根在哪，症状在哪

- **根**：② 的那个问题 ——「这个节点要不要顺序边」——必须**只由一个地方答**，且答的时候**访问项在里面**。
  今天它是**三个答案、两套形状**：尖端 `nodeTakesAnOrder`（带 `operatorHasResourceAccesses`）/
  `lane/editview-block` 的 `OrderBearingTerms` 四词（**不含**访问项）/ 尖端计划与封印侧的 `takesNoOrder`
  （只有 `nodeIsFreelyArrangeable && !nodeStandsForItsRegion`，`runtime/graph.cpp:1054`、`graph_edges.cpp:1079`）。
  这三处只要还在，读的位次就会在某些路径上丢；`8ddef50ef7` 修好的是 builder 那一路，退回去的路还在。
- **症状一（①）**：一条用例把**规范顺序**当成**草稿顺序**读。根不在编译器，在用例的前提（证据页 `50a9389976` 的
  两条 FAIL 与"4 -> 4"就是前提失效的读数）。它之所以是症状而不是独立缺陷：草稿答自己的顺序是**对的**，
  错的是把它当规范顺序的那一侧。
- **症状二（③）**：区域出口的类型从同一份记录里取"最后一条写"，于是两条写法分家。它落在"顺序边"的**消费者**一侧；
  修它要么落在这条记录的定义（哪些写算"最后一条"、区域的出口到底取什么），要么落在区域规则本身 —— 这正是 ④ 里
  那条**还没裁**的规则。**在这一条被裁之前动 ③，等于替决策者裁了它。**

一句话给下一轮：**先把这个问题的业主定下来（facts 层一个答案，访问项在里面），①②③ 才不会各自被修一遍。**

## 附：出处一览（照抄，未重新取证）

| 用途 | 出处 |
| --- | --- |
| ① 规则原文 | `src/stdlib/graph.cml:97-99`；`graphs_of` `:83`、`graphs` `:107` |
| ① 用例失效 | `test/cases/trans/spelling/greedy.cml:29`（导入）、`:128`/`:129`/`:139`/`:140`（正文） |
| ① 读数与判词 | `internal/reports/2026-11-29-greedy-canonical-pairing-real-red.cn.md`（`50a9389976`），run `20261129_100328_70512_nm4i`、`20261129_100243_88028_sguc`、`20261129_100310_62340_aifw` |
| ② 尖端 | `8ddef50ef7`（`origin/integration` = `ff9271069d` 的祖先）：`builder_helpers.h:753`/`:784`、`builder_resources.cpp:1264`/`:1411-1415`、`facts.cpp:1615`/`:1624`、`facts/include/camel/facts/arrangeable.h:109` |
| ② 另一套 | `lane/editview-block`：`facts/include/camel/facts/arrangeable.h:150`/`:163`、`runtime/graph.cpp:1087`/`:1106`、`graph_edges.cpp:1080`/`:1093`、`graph_encode.cpp:320`、`consistency.h:54` |
| ② 尖端第三个答案 | `origin/integration:runtime/graph.cpp:1054`、`runtime/graph_edges.cpp:1079` |
| ③ 读数 | `test/tools/writing-freedom.mjs` 的 `shape:` 行、`test/tools/same_graph.py` 的 `the node and edge relation is not one`；`internal/reports/2026-11-29-a-number-where-the-content-is.cn.md` §1 |
| ③ 判绿与撤回 | `c9ece8b9c4` → `81bc608241` → `c58f86e874` |