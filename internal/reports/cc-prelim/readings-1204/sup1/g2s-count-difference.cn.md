# 原页 G2s 的 15 图 / 164 节点 与 本读的 3 图 / 32 节点：差在哪

**一句话结论：差在树。** 原页的树 `9e62d629ed`（2026-12-03 22:37）**不包含**那几笔"宏把被替换调用的图一并丢掉"的提交（`10cf8c3775`/`7ca25796b0`/`c2618ddb66`），它们经 `191f122537`（2026-12-04 02:41 的合并）才到这个尖；原页读数在 2026-12-04 00:34 取的，比它早 2 小时。**不是计数口径、不是装。**

## 1. 两行原文（同一个字段，同一个量具）

| | 树 / 装 | `GRAPH_STATS` |
|---|---|---|
| 原页 G2s（`macro-reads-config.txt`，未改） | `9e62d629ed` / RelWithDebInfo `ccbf60ecc564` | `"graphs":15,"nodes":164,"edges":180,"opers":59,"direct_calls":11,…,"graph_names":["__root__","main","weights","score","fs::read_text","str::lines","__g_86__","__g_87__","__g_88__","str::replace","str::trim","str::starts_with","str::trim_start","str::trim_end","str::is_space"]` |
| 本读（`evidence-raw.txt` §3，reps=3 相同） | `6b5a8630e7` / Release `9d18fda7d3e2` | `"graphs":3,"nodes":32,"edges":29,"opers":11,"direct_calls":2,…,"graph_names":["__root__","main","score"]` |

**两边都是 `std::macro std::stats std::nop` 的 `GRAPH_STATS`，都是同一个 `graphs` 字段。** 所以"口径不同"这条**按构造就排除了**：同一个量具的同一个字段，一边读 15、一边读 3 —— 只能是喂进去的程序（树）不同。

## 2. 三选一的逐条排除

### (A) 树不同 —— **成立**（证据三条）

① **祖先判定**（在 `D:\Projects\Camel-wt\cond-262` 上跑）：

```
$ git merge-base --is-ancestor 10cf8c3775 9e62d629ed   ; echo $?    → 1   （不在）
$ git merge-base --is-ancestor 7ca25796b0 9e62d629ed   ; echo $?    → 1   （不在）
$ git merge-base --is-ancestor c2618ddb66 9e62d629ed   ; echo $?    → 1   （不在）
```

② **时间线**：

```
9e62d629ed  2026-12-03 22:37:00 +0800   原页的树
10cf8c3775  2026-12-02 20:54:08 +0000   "std::macro: what a replaced call called is dropped from the graph dependencies"
7ca25796b0  2026-12-02 20:54:08 +0000   （同题，另一侧）
c2618ddb66  2026-12-04 02:08:10 +0800   "macro: the rewrite leaves the graphs the replaced call named, as the branch end does"
191f122537  2026-12-04 02:41            Merge the lane at c2618ddb66 …   ← 这些提交由它进主干
原页读数   2026-12-04 00:34:23          ← 早于 02:41 的合并
```

即：**原页读数时，回收图的代码还不在它的树里**；本尖有。

③ **机制与症状对得上**（`10cf8c3775`，`src/stdlib/std/macro/rewrite.cpp` 只加 12 行）：

```cpp
 const auto *replacedHeader = draft.header(draftNodeId);
 const bool calledAGraph    = replacedHeader != nullptr &&
                           (replacedHeader->kind == GCNodeKind::Func ||
                            replacedHeader->kind == GCNodeKind::Bind);
 const camel::runtime::GraphId replacedCallee =
     calledAGraph ? draft.calleeIdOf(draftNodeId) : camel::runtime::kInvalidGraphId;
 draft.eraseNode(draftNodeId);
 if (camel::runtime::isValid(replacedCallee)) {
     draft.dropUncalledGraphs(std::span<const camel::runtime::GraphId>(&replacedCallee, 1));
 }
```

提交说明原话：

> The table of graphs a graph depends on kept the callee of a call a macro replaced, so the library instance the macro was written in (the body of `with_grad`) stayed reachable from the program it was expanded out of.

**这正是原页那 15 张图的样子**：`weights`（被替换的那个调用）、`fs::read_text` 与 8 个 `str::*` 助手、`__g_86__/__g_87__/__g_88__` —— 全是被替换调用**曾经引用、而宏展开后没有人再调用**的库图；`direct_calls 11`（新读 2）、`edges 180`（新读 29）也正好是"调用点还在依赖表里"的指纹。原页自己的 G1s→G2s（181→180 边、12→11 调用、**图数仍是 15**）就是"调用被换掉了、它引用的图没被丢"的指纹。

### (B) 装不同（RelWithDebInfo → Release）—— **排除**

- 装只决定"哪些检查被编进去/怎么答"（例如 `commitChecksAskedOf` 那句"是调用者的答案，也是一个**装的**答案"），**不决定一个程序有几张图**。
- 更硬的一条：即使把两枚装看成同一代码，**旧树里根本没有 `dropUncalledGraphs` 这行调用**（见 (A)①）——所以无论编译成什么配置，旧树都不会丢图。
- 附带的差别（`edges` 181 vs 168 在"无宏"那条上也不同）来自树，不是装：本尖 retire 了控制边（`5ff04f01c7` "The control edge is retired: the order a graph carries is its SYNC edge"），边数因此变。

### (C) 计数口径不同（`GRAPH_STATS.graphs` vs gir 里"画出的簇"）—— **排除**

这条要正面对着，因为表面上很像。本尖上**两个量具的读数一致**：

| 量具 | 结果 |
|---|---|
| `std::macro std::stats std::nop` | `"graphs":3,"nodes":32` |
| `std::macro std::gir std::nop`（`gir-after-macro.dot`，84 行，md5 `a17fb116…`） | `subgraph cluster_` **2** 个（`label="main"`、`label="score"`）＋ 外层根图 `__root__` ⇒ **3**；节点行 **32** |

即 `graphs` 记的就是"整个程序里有几张图"，gir 把每张图画成一个 `cluster`（根图是外层），**3 = 2 + 1、32 = 32**，两个数对得上。所以在本尖上不存在"同一个数两种口径"的余地，也就更不能解释 15 与 3 的差。

> 反过来说：**如果**在同一棵树、同一枚装上 `std::macro std::stats` 读 15、而 gir 只画出 3 个簇，那才叫"同一个数按两种口径读"。本尖不是这种情形，两条命令给的是同一个 3。

## 3. 结论与"对论文的影响"（三句）

1. **原页的 15 图 / 164 节点没有错**，它在它那棵树上就是真值；本页不改它一个数，只在原文末尾加一句指到这里。
2. **本读的 3 图 / 32 节点也是真值**，而且 `gir-after-macro.dot`（84 行）与它逐项对上 —— 所以"宏那一步就把配置读成常量、文件只读一次、权重是常量"这条**用新的 3 图读数支撑**，比旧页更干净：旧树还留着 11 张死图，容易被误读成"宏没做完"。
3. 两页之间不是互相矛盾，是同一句话在**两个不同的树**上的两次读数；差异由 `10cf8c3775`（及同族的 `7ca25796b0`、`c2618ddb66`）解释，那几笔正是"把被替换调用引用的图从依赖表里丢掉"。

## 4. 红线执行情况

- `macro-reads-config.txt`：**数字与行一个未改**；文末加了一段 `### NOTE`（只加不删），写明"本页这一版在树 `f5e634f4f60c` 上重读，`std::macro` 之后是 3 图 / 32 节点，不是本页的 15 / 164；差在树，见 `g2s-count-difference.cn.md`"。
- `macro-reads-config.meta.json`：只加字段 `reread_at_a_later_tree`，不删不改原有字段。
- 本页与 `evidence-raw.txt` 都是**新文件**。