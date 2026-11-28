# ①「建图一次到位」的材料：progen 两条坏图读到的子遍顺序与两处根（候选级）

本文是**只读定位**的产物：给 `D-1128-180` 的 ① 一项（「建图一次到位」）提供材料。
读的是 `origin/integration = 642f7f539669851277d8480980223a628742ffc7`（工作树 `00af6c0aee` 落后，故用
`git show <tip>:path` 读，行号是**那个 tip 上**的行号）。**没有改任何代码、没有跑构建**；
两条都是「候选 + 依据」，**不是「已定位」**。

判据出处：`src/kernel/runtime/graph_edges.cpp:516-523` —— sync 边的两端必须同属一个 block：

```
516:  if (controlBlockOf(edge.user) != controlBlockOf(edge.pred) && !terminalValueGate) {
517:      bad(std::format(
518:          "joins two blocks: {} is in the block of region {} and {} in region {}",
```

## 一、`std::opt` 的子遍顺序（这是 seed 11 的先决）

入口 `src/stdlib/std/cxx/opt/opt/opt.cpp:18`：`return simplifyGraph(context_, program, config_, os, 16, this);`（16 轮）。

`simplifyGraph`（`src/stdlib/std/cxx/opt/generic/generic.cpp:1979`）**每一轮**依次跑：

| 序 | 子遍 | 位置 | 原文（截断到调用） |
|---|---|---|---|
| 1 | 引擎：devirtualize + specialize + inline | `generic.cpp:2053` | `program = applyOptimizeRewritePass(context, program, config, &optChanged, &inlineReport);` |
| 2 | `std::cxx::fold` | `generic.cpp:2059-2069` | `rewriteReachableGraphs(..., "std::cxx::fold", [&](GraphTransaction &t) { return foldDraft(t, *context, roots, config.constantBudgetBytes); }, ...)` |
| 3 | `std::cxx::cse` | `generic.cpp:2070-2078` | `rewriteReachableGraphs(..., "std::cxx::cse", cseDraft, ...)` |
| 4 | `std::cxx::algebra` | `generic.cpp:2083-2090` | `const std::string algebraPass = config.safeFloatingPoint ? "std::cxx::algebra safe_fp=true" : "std::cxx::algebra";` 后 `applyRegisteredPass(program, algebraPass, context, os, caller)` |
| 5 | `std::cxx::dce` | `generic.cpp:2094-2102` | `rewriteReachableGraphs(..., "std::cxx::dce", [](GraphTransaction &t) { return dceDraft(t); }, ...)` |
| 收尾 | `std::cxx::order` | `generic.cpp:2018-2031`（`finish` lambda） | `rewriteReachableGraphs(..., "std::cxx::order", [](GraphTransaction &t) { return reduceOrderDependencies(t) + reduceControlDependencies(t); }, ...)` |

引擎内部（`src/stdlib/std/cxx/opt/inline/engine.cpp`）：`kMaxSessions = 32`（`:1491`），每 session 走
`applyRuntimeOptimizeRewrite(...)`（`:1502`），**每个 session 结束都问一次边界检查**
`checkPassBoundary(context, stepName, *program, *rewritten)`（`:1525`，注释 `:1513-1524` 自己说明：没有它，
"the engine's own steps -- devirtualize, specialize, inline -- go unchecked, and a splice that drops an effect or
moves one past another on the same resource"）。

**为什么这一段落在 ①**：`std::opt` 的每一轮都是「先建好的图、再被五遍轮流改接」，而 seed 11 与 seed 25 都产生于这五遍之一，
所以「建图一次到位」要动的内容正是这张顺序表（谁在建完之后改了块/区域，谁改了图的身份）。

## 二、seed 11：`graph '__root__': sync edge 9 -> 105 joins two blocks: 9 is in the block of region 0 and 105 in region 20`

三个候选（都是「建完之后再改接块/区域」的机制）：

1. **`std::cxx::order` 的 `reduceControlDependencies`**（收尾那一遍）——`src/kernel/runtime/control.cpp:419-433`：
   ```
   419:  if (considerSync) {
   420:      for (gc_node_ref_t predecessor : sync) {
   421:          if (implied(predecessor)) { ++removed; continue; }
   424:          }
   425:          syncKeep.push_back(predecessor);
   427:      }
   431:  if (considerSync && syncKeep.size() != sync.size()) {
   432:      draft.setSyncInputs(user, syncKeep);
   ```
   它**按「control 依赖已被删掉」重新决定一个节点还留哪些 sync 前驱**；`implied()` 判错时，留下的就是一条跨 block 的 sync 边。
2. **引擎 inline 拼接**：`src/kernel/runtime/draft_inline.cpp:1848` `addSpliceOrderEdges(...)`，调用点 `:2773`
   （参数 `slotsBefore, callBlockRegion, orderPreds, orderFollowers`）。它写的是 order 边，**但判块的复核有一处缺口**：
   `:1848-1878` 对 `id` 与 `user` 都查了 `controlRegionOf(...) == blockRegion`，
   而 `:1871` 取的 `exit = chainExitOf(draft, id)` 的 region **没有复核**，边却是 `user <- exit`。
   同一段拼接还改 sync 输入（`src/kernel/runtime/draft.cpp:1582`、`:1604` `setSyncInputs(place.entry, only)`）。
3. **`placeLostStatements`**（`generic.cpp:1386`，与 fold 那一遍同族）：`:1443-1449`
   ```
   1443:  for (const auto &[id, next] : plan) {
   1447:      const gc_node_ref_t only[1] = {id};
   1448:      draft.setSyncInputs(next, only);
   1449:      camel::runtime::appendControlDependency(transaction, id, next);
   ```
   它重建链时用 `sameSyncBlock(view, id, next)`（`:1432`）判「同块」，**而那是在改写之前判的**；改写把另一端搬走时，落下的 sync 边就跨块。

**为什么这一段落在 ①**：三个候选没有一个「建图时少写一条边」，全部是「图已经建好、之后某一遍把它改接到另一个块/区域」——
这正是 ① 要删掉的那一类（建图时一次到位，就不该有事后改接的机会）。

## 三、seed 25：`graph 'w34$spec19' node 3 (10): passes a string as ordinary argument 0 of 'r1$spec40', which takes a int`

调用链：

```
specializeDirectFuncInDraft                         src/kernel/runtime/draft_inline.cpp:1426
  → collectDirectFuncSpecializations(...)           :1439-1440
  → specializeGraphWithBindings(session, calleeGraph, bindings,
        boundedTypeSpecialization ? kTypeSpecializationTag : "spec",
        session.nextSpecializationNonce())          :1512-1517
  → base 选择 / 副本→根的回退                        :1092-1145
```

`base` 选择那段的原文（就是「以副本为 base 再特化」的口子）：

```
1092:      const GCGraph *root = baseGraph;
1095:      if (const ProgramSpecializationKey *origin = session.specializationOriginOf(baseGraph->id())) {
1099:          // ... Such a copy is specialized from itself, the way it always was.
1108:          const bool reachable = erasuresOnly && rootGraph != nullptr && std::ranges::all_of(
1117:          if (reachable) { root = rootGraph; accumulated = origin->bindings; onCopy = true; }
1126:      std::vector<RuntimeSpecializationBindingKey> incoming =
1127:          makeRuntimeSpecializationKey(baseGraph, bindings).bindings;
1134:              if (!rootIndex.has_value()) {
1137:                  // the entry names a graph this session cannot rebuild from, so the call is
1138:                  // specialized from the graph it names, as it was before there was an entry.
1139:                  root = baseGraph; accumulated = {}; onCopy = false; break;
1146:      const std::vector<RuntimeSpecializationBindingKey> merged = mergeBindingKeys(accumulated, std::move(incoming));
```

设计侧口径（`src/kernel/include/camel/runtime/specializations.h:17-22`）：

> An entry names the graph the copy derives from -- **the root, not the copy** the chain happened to …
> a copy is the root with formals erased, and **a copy of the copy would be the same graph under a second name**.

**判断（候选级）：同根。** 两处 fallback 之一成立时（`:1099` 的 lift 情形、`:1139` 的「根上找不到同位置 formal」），
`root` 退回 `baseGraph` 自己 —— 而 `baseGraph` 来自 `calleeGraph = draft.calleeGraphOf(funcNodeId)`（`:1434`），
**它本身可能已经是一个 `$spec` 副本**（本例 `w34$spec19` 里的 `r1$spec40` 正是这个形状）：
于是「`$spec40`」就是从 `$spec19` 再特化出来的**副本的副本**。随后 `incoming` 的 binding 序号按**副本的**位置算（`:1126-1127`），
调用点又用 `it->index` 索引**副本的** norm 输入（`:1520-1536`）；一旦前一层的 erasure 移动过 formal 位置，
**实际参数就会落到另一个形参上** —— `string` 实参落在 `int` 形参上就是这条的症状。

**为什么这一段落在 ①**：它违反的是「图的身份」这一条 —— 设计页明说副本的副本「就是同一个图在第二个名字下」，
而 ① 要的是一次建到位（一个请求对一个图），不该存在「以副本为 base 再特化」这条路。
**改判条件（我方先记下）**：若查到根后发现 seed 25 只与「特化 engine」有关、与建图无关，则改判给 ③。

## 边界

- 本文**只读**得出：读数 tip `642f7f539669851277d8480980223a628742ffc7`，未跑构建、未改代码。
- 两处判断都是**候选 + 依据**；seed 25 的「同根」是**候选级**，未做二分印证。
- 与 `lane-misc` 的 `internal/reports/2026-11-28-refactor-1-graph-in-one-pass.cn.md` **不同文件**：那份写 ① 的正文，这份只供材料。