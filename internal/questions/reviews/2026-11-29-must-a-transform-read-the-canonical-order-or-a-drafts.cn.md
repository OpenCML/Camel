# 遍该读 canonical 顺序，还是 draft 的写法顺序

- 时间：2026-11-29
- 缘起：`test/plans/feat/trans/spelling.plan.toml#canonical_pairing` 的一条红（`trans.spelling`），在尖 `0c46e32704` + 枝 `lane/expectations-follow-the-ruling @ 5dce34327a`（该枝只补了 `graphs` 的 import）上单跑
- 对象：`test/cases/trans/spelling/greedy.cml`（`greedy::fuse` / `fuse_round` / `muls_in_nodes_order` / `fuse_pairs` / `same_product`）、`src/stdlib/graph/read.cpp`（`nodesKernel`）、提交 `717ebc3f2e`
- 相关：设计原则 9.5（图接口看不见写法）；`internal/questions/2026-11-27-is-a-rewrite-transaction-per-graph-or-per-program.cn.md`（重写事务的作用域）；`internal/questions/2026-11-23-does-a-graph-view-name-the-graph.cn.md`（一份草稿答它的什么）

一句话：这条红不是"某条用例赶不上语义"，它断在**一条性质该不该成立**上 —— 一个遍的输出能不能依赖程序**怎么写的**。

## ① 规则链

`greedy::fuse` 是一条用 Camel 写的 pass（`test/cases/trans/spelling/greedy.cml`），它的判据一路是：

- `:149` `export func fuse::<F>(f: F) => F! when is_function::<F>() { return fuse_round(f) }`
- `:127` `func fuse_round::<F>(f: F) => F! sync {`
  `:128 let d = open(f)`；`:129 graphs(d)->foreach<func (g: Graph) => void { fuse_of(muls_in_nodes_order(g)) }>`；`:132 return commit(d)`
- `:121` `func muls_in_nodes_order(g: Graph) => Node[] { return nodes(g)->filter<is_multiplication> }`
- `:51` `is_multiplication`：`op_name(op(n))` **精确等于** `':op/mul_l'` 或 `':op/mul_f'`
- `:99` `func fuse_pairs(muls: Node[], at: int) => void`：**只比相邻两个** —— 相等则 `replace(muls[at + 1], muls[at])` 并跳到 `at + 2`，否则滑一格；整体不搜索
- `:90` `func same_product(a: Node, b: Node) => bool { return op_text(a) == op_text(b) && same_operands(inputs(a), inputs(b)) }`
  其中 `:78 same_operand` = 同一个节点（`a == b`）**或** 两个同值的 `int`/`i32`/`bool` 常量（`same_constant` → `same_value::<T>`）。操作数**逐位、按同一顺序**比。

所以这条遍的全部语义可以写成一句：**在 `nodes()` 给的那个顺序里，把相邻的同值 product 两两替换掉。**

## ② 分界：绿过，红的起点是 `717ebc3f2e`

红表（`internal/reports/*reds.tsv`）里：

- `2026-11-24-promotion-2/3/4-reds.tsv`（1205 / 1082 / 1204 行）**没有** `trans.spelling  canonical_pairing`
- `2026-11-26-promotion-8-reds.tsv`（627 行）**没有**它
- `2026-11-27-promotion-19-reds.tsv` **有**它，此后每一份都有（24、25、26、66…90）

`test/cases/trans/spelling/greedy.cml` 在 promotion-8 与 promotion-19 之间**只被一笔改过**：`717ebc3f2e`（2026-11-26 17:41，"graph: a draft's nodes are the nodes the queries read, so `region_of` reads the draft's own regions"），而那笔对读哪张图的改动只有三行：

```
-    let t = open(f)
-    graphs_of(f)->foreach<func (g: Graph) => void {
-        fuse_of(t, muls_in_nodes_order(g))
+    let d = open(f)
+    graphs(d)->foreach<func (g: Graph) => void {
+        fuse_of(muls_in_nodes_order(g))
```

即：**从 `graphs_of(f)`（已发布图）换成 `graphs(d)`（draft）**。这条用例在 promotion-8 时是绿的，从这一笔起变红。

## ③ 实测：draft 上 `nodes()` 不是 canonical 顺序，于是配对只在一种写法下发生

`src/stdlib/graph/read.cpp:231-234`（`nodesKernel` 的注释原文）：

```
// A draft has no canonical order to give: its places are the order its nodes were made in, and the
// commit numbers them by the walk a published graph gets. So a draft answers its own nodes
// in that order -- the order of the slots it holds, removed ones skipped -- and `id` of one of
// them is what is refused (design principles 9.5).
```

代码同一函数里：draft 走 `:235-248` 的 slot 顺序；**已发布图**才走 `:255 canonicalNodeRefs`（canonical 顺序）。

用例两个写法是同一个程序（`(x*2 + x*2) + y*3 + x*y`），只在书写上不同：`A` 把两个 `x*2` 隔着 `scaled` 写，`B` 把两个 `x*2` 连着写。在 `0c46e32704` 的二进制 + `5dce34327a` 的库上量（仓库外临时探针，仓库文件未动）：

| 量 | 结果 |
|---|---|
| 两种写法、过遍前的 canonical 文档 | 都是 `f49582b3ae6300fae31b9c9c2654a678f77125942ba182ab460ebc4709b4746d`（**同一份**） |
| draft 里 4 颗 mul 的顺序（按 creation id） | `3 (x*2)`、`5 (y*3)`、`7 (x*2)`、`8 (x*y)` |
| 相邻比较（`fuse_pairs` 逐格） | `3 vs 5` DIFF、`5 vs 7` DIFF、`7 vs 8` DIFF ⇒ **`replace` 一次没调** |
| 写法 A 过遍后 | `f49582b3…`，**4 颗 mul**（与过遍前同一份） |
| 写法 B 过遍后 | `f2f5e7d7…`，**3 颗 mul**（融合了一对） |

两件事同一条原因：

1. **A 融合 0 颗**：相等的那两颗（`cid 3` 与 `cid 7`）在 draft 的顺序里不相邻，`fuse_pairs` 只比相邻 ⇒ 没什么可融合。用例的判词正是这一句：
   `FAIL: the pass fused nothing (4 -> 4 multiplications), so the reading is vacuous: the greedy pairing found no pair of equal products in the canonical order`
2. **B 融合了 1 颗**：`B` 恰好把两个 `x*2` 连着写，它们在 slot 顺序里就相邻 ⇒ 配对成功。
   于是过遍后的两份文档不再相同：`canonical by nodes a=f49582b3… b=f2f5e7d7… same_graph=False`，用例的判词是
   `FAIL: the two writings are two canonical forms after greedy::fuse: the transform read an order that depends on how the program was written`

**这才是这条红的形状**：不是"这个 pass 坏了"，是**它的输出取决于程序怎么写的** —— 换个写法就多融合一对。过遍前两种写法是同一份 canonical 文档，过遍后不是了。

## ④ 我的默认做法：什么都不动，让它保持红

- **语义不动**：`nodes()` 对 draft 答 slot 顺序是设计原则 9.5 明写的（"A draft has no canonical order to give"），不是缺陷；改它就是改语义。
- **这条红保持红**：它现在报的两句话都是真的，而且正是这条用例存在的理由；在裁定之前把它改绿，等于把"canonicity 该不该成立"这个问题从测试里抹掉。
- **不改用例前提**：把注释里"它们在 canonical order 里相邻"改成"看写法"，等于替作者回答"遍可以依赖写法"。
- **不改 pass**：`greedy::fuse` 是这条用例的被测对象，也是"遍在 draft 上工作"这一模型的样本；改它等于用一个修法掩盖一个裁定问题。

## ⑤ 两个候选修法与代价

**候选一：canonicity 必须成立 —— pass 在已发布图上取序，只在 draft 上写。**
做法：`commit` 之后重新拿到已发布的函数，用 `nodes()` 的 canonical 顺序算出该融合哪些节点，再开第二个事务写回（或给 draft 一个"已发布顺序"的查询）。
代价：一个遍变成两轮"提交/重开"，每个融合遍都要付这份结构成本；并且要回答"第二轮看到的是不是第一轮那张图"（写回之后的编号会变）。收益：这条用例的前提、名字、判词全部原样成立，`std::jgir canonical` 与"两种写法一份图"的承诺继续有测试钉着。

**候选二：draft 上的遍本来就可以依赖写法顺序 —— 用例的前提与名字一起过期。**
做法：删掉"canonical order 里相邻"这个前提，用例改成断言"在写作顺序里相邻的同值 product 会被融合"，并把 canonicity 的承诺从这条用例里撤掉（`greedy::fuse` 变成一个**反例**：它演示 draft 上能读到什么）。
代价：设计原则 9.5 的"图接口看不见写法"失去一个 Acceptance；"两种写法一份 canonical 图"这条性质此后没有用例钉着，除非另写一条只在已发布图上跑的用例。

**第三件事不属于修法**：不论选哪个，都要先回答"一个遍在 draft 上工作时，'canonical 顺序'这个词还对不对任何东西说话"。这决定候选一是"照做"还是"补一个查询"。

## ⑥ 请作者裁的一句话

**一个重写遍的输出，允不允许依赖程序是怎么写的？**
若不允许，`greedy::fuse` 必须在已发布图上取序（候选一），这条红是一个真缺陷；若允许，这条用例的前提与它的名字一起过期（候选二），红的原因是语句过时。本页不裁这一句。

## 答复（决策者，2026-11-29）

都不取，遍的输出不能依赖程序的写法。docs/design/graph-editing/README.cn.md"确定性"一条：`nodes`、`graphs` 按规范顺序返回，两种块都不放宽；设计原则 9.5 同此。本页默认把"答槽顺序"说成 9.5 写的，正好相反。

修法：草稿上的 `nodes` 按草稿**当前**结构的规范顺序回答，用同一套规范遍历；`src/stdlib/graph/read.cpp` 草稿分支那段注释一并改。遍和用例都不动。验收：`trans.spelling#canonical_pairing` 原样转绿，两种写法过遍后哈希相同。
