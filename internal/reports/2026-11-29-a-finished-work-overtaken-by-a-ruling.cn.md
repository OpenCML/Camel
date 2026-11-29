# 一件做完了却没交回的活：在落后 149 笔之后，它的前提被尖端的一条书面判词推翻了

工作树 `D:\Temp\each-fannkuch`，车道 `lane/each-fannkuch-payload`。这一页写一件事，不是修一个东西：
**一次做完、有读数、却没有交回的重构，被时间与尖端的一条判词同时作废了**——以及为什么它不算白做。

## 1 这件事是什么

五个提交，一件事：**“这个节点是不是它所拥有区域的代表”只有一个答案**，四个调用点都改问它。

| 提交 | 一处手写表 | 改成 |
| --- | --- | --- |
| `4f47311ea7` | `graph_edges.cpp` 的完成图副本、`builder_helpers.h` 的草稿副本、`graph.cpp` 里 `takesNoOrder` 与 `carriesOrdering` 的 switch | 一个模板体，两个表示共用；kind 那一半问 `ownsControlRegions` |
| `8e05eee31e` | `draft_inline.cpp` 的 `nodeOwnsRegions` 自己写的 `Brch/Join/Loop/Each` | `ownsControlRegions(kind) \|\| kind == Join` |
| `b5e3534d9e` | `tiles/src/region_outline.cpp` 的 `keepsOrder` 自己扫 region 表 | 问 `nodeStandsForItsRegion` |
| `2264077c93` | `cxx/opt/generic/generic.cpp` 的链位规则 | 同上 |
| `a1ac2c568e` | `writings_deletion.cpp` 的效果分支手写 `Loop`/`Brch` | 问 `ownsControlRegions` |

交接页在 `7e5206ed82`（`internal/collab/each-region-owner-predicate-handover.md`）：一件发现分三问记，
can-move / can-be-statement / can-delete 各有自己的判据。

## 2 它的读数（当时成立，且是逐笔量的）

- **四层并集 name-for-name 不变：87 red，不多一个不少一个**——`feat/compile`、`feat/opt`、`feat/trans`、
  `feat/consistency`，逐笔复量：`20261129_083418_66172_ejnx`、`20261129_084958_50716_6xac`、
  `20261129_085622_77132_1huk`、`20261129_092309_64484_fma1`。
- **一层数**：`test/plans/feat/opt` 1501 tests / 1497 passed / 4 failed，与改前同名（`20261129_092127_57688_8wty`）。
- **行为读数**：把 comprehension 降到 EACH 的探针，改前改后都打 `[4, 16, 36]`（`20261129_085421_53924_c3xx`）。
- **一句话结论**：这是一次去重，不修行为；**当时树上没有任何程序能显示差别**。

## 3 尖端那条判词

`src/compile/src/gir/builder_helpers.h:726-732`（现值即尖端树，我换底后逐字读到）：

```
        // An `Each` owns regions as a branch and a loop do, so this is the same question for it;
        // it is answered "no" because the graph that would make it matter cannot be committed (a
        // write inside an each body has no order between rounds, `resources.cpp`,
        // `orderIncomplete`), not because "no" is the answer an each deserves. The change is the
        // three places together -- here, `is_chain_statement` and `nodeStandsForItsRegion`
        // (`src/kernel/runtime/graph.cpp`, `src/kernel/runtime/graph_edges.cpp`) -- never one.
        return false;
```

三件事同时发生：

1. 尖端已经有了单点：`src/kernel/include/camel/runtime/graph.h:198` 声明
   `bool nodeStandsForItsRegion(const GCGraph &graph, gc_node_ref_t ref);`，`graph_edges.cpp` 的
   `standsForItsRegion` 直接调它；`ownsControlRegions` 在 `graph.h:573`。
2. 尖端**书面**决定 EACH 这一问**故意答 “no”**，并给出理由（能 commit 的图里那个差别不成立：
   EACH 体内的写在轮次间没有序，`resources.cpp` 的 `orderIncomplete` 先拒）。
3. 尖端还规定了改法：**“三处一起改，永不单改一处”**。

## 4 为什么这推翻了我的前提（不是推翻读数）

`4f47311ea7` 的前提是：**四处手写表都把 EACH 漏了，于是 EACH 被当成普通值节点**——在它的树上，这句话
成立（四个副本确实各自写了 `Brch`/`Loop`）。但 149 笔之后，尖端把同一件事**重新决定**了：单点已经存在，
且对 EACH 的答案是一个**有理由的 “no”**，还附了“三处一起改”的条件。于是在尖端的树上，我这条枝做的事
不再是“补上一个漏掉的答案”，而是**换掉一个已经写明的答案**——而换它的条件（三处一起、`is_chain_statement`
同改）不在这五笔里。

配合试合读数，结论干净：`git merge-tree --write-tree origin/integration <tip>` 在这一组上 exit=1，
真冲突 `src/compile/src/gir/builder_helpers.h`、`src/kernel/runtime/graph_edges.cpp`——**分歧不是文本的，
是判词的**。

## 5 为什么这不算白做

- **它把“三处（其实是四处）一起改”这句话变成了可核的证据**：哪四处、各自长什么样、改成什么、改后四个
  读数的 run id 全在提交消息里；尖端那条判词说“三处一起改”，但没写清第三处的形状——`7e5206ed82` 的页
  把 can-move / can-be-statement / can-delete 三问与各自的读数、以及两条“最像但不是”的近邻
  （`isChainStatement` 含 GATE，`nodeIsFreelyArrangeable` 是对分支/循环区域求合）写下来了。**如果将来真要
  在尖端做这件事，这份地图是起点。**
- **它把“零行为改变”量成了四层并集的 name-for-name**，而不是“我看着不像会变”。这是这条枝最值钱的部分，
  因为下一个做这件事的人可以直接复量同一组 plan 名字。
- **它证明了一个可复用的判据**：一次“纯去重”的重构，读数再齐，也只能说明**在它自己的树**上零行为改变；
  149 笔之后，那个前提必须重验——**读数跟着树走，不跟着提交走**。

## 6 存档位置与形态

- 标签：`archive/2026-11-29-each-fannkuch-G1` → `8d834c42b0`（含 G1 的五笔 + 交接页 `7e5206ed82`，共
  6 笔；标签不进 `lane/` 闸门计数）。
- 不合：与尖端书面判词相撞、两个真冲突文件，见 §3/§4。
- 这条枝之后的形态：只把 4 件读数层（G3 记录重读、G4 greedy 页、G5 计数 pin 审计页、G6 cml lambda 页）
  换底搬到尖端上，G1+G2 不再出现在 `integration..HEAD` 里。

**一句话**：这不是一次失败的修复，是一次**按时做完、按规矩量了、却在交回之前被尖端的一条判词改了题意**的
重构。它的价值从“改了代码”变成“留下了为什么不能这样改的证据”。