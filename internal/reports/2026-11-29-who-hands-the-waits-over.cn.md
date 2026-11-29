# 谁把等待交出去：四处删除者、四格读数、一条被实测改对的判据

这一页写一件事：`std::opt` 与其上下游里**删节点/搬节点的地方，被删节点身上的等待有没有接收者**。
它不是修一个缺陷的记录，而是**把“代码上成立”和“实测上为零”分开**之后留下的账：

- 代码上确实成立：`GraphDraft::eraseOrphanedChainGates` 从头到尾**不读**被删 GATE 的 `ctrlInputsOf`
  （判据：`git grep -n 'ctrlInputsOf' -- src/kernel/runtime/draft.cpp` 在 `2499-2589` 内只有 `:2576`，
  且参数是 **user**）。
- 实测上为零：四处各自装一个探针、各跑一次，**真缺口 0 处**——四处里两处是设计让它为零，两处是显式交接，
  一处是集合恒等。
- 所以今晚**没有一行内核代码要改**，只有一条判据被实测改对。

探针与靶例留在工作树 `D:\Projects\Camel-wt\sweep-hands`（未提交，非本页内容）；本页只记机制、读数、判据与边界。

## 1 四处删除者各自的交接机制

### ① `GraphDraft::eraseOrphanedChainGates`（`src/kernel/runtime/draft.cpp:2499`）——**集合恒等于链前驱**

入口条件（`:2527-2529`）：必须是 GATE、有 sync 入边、**没有** sync 后继、够不到块值。它的交接清单只有一处来源：

```
:2533  const std::vector<gc_node_ref_t> predecessors(
:2534      syncInputsOf(id).begin(),
:2535      syncInputsOf(id).end());
```

逐用户写边（`:2571-2579`）：链语句写 `appendChainStatement(user, pred)`，否则写 `appendControlEdge(user, pred)`。
**被删 GATE 自己的 `ctrlInputsOf(id)` 不在任何清单里**，随 `:2585` 的 `eraseNode(id)` 一同消失——
`eraseNode` 交出去的是链（`closeChainOver`）与顺序边（`spliceOrderEdgesOver`），也不含 ctrl 入边。

**实测**：37 次删除，其中 3 次的 `ctrl_in` 非空，**三次的 `ctrl_in` 都恰好等于它的 `sync_in`**（`35=35`、`30=30`、`19=19`）
⇒ 这三次要交的集合本来就被 `predecessors` 覆盖 ⇒ **0 次越界**。

### ② `GraphDraft::dissolveUnorderedGates`（`draft.cpp:2631`）——**构造性安全**

入口守卫（`:2649-2650`）：

```
if (!h || h->kind != GCNodeKind::Gate || !syncInputsOf(id).empty() ||
    !ctrlInputsOf(id).empty() || normInputsOf(id).empty()) {
    continue;
}
```

**带 sync 或带 ctrl 入边的 GATE 根本进不来**——它只处理“纯转发、什么都不等”的 GATE。
其余半边：它带 **order 入边**的，由 `eraseNode` 的 `spliceOrderEdgesOver`（`src/kernel/include/camel/runtime/draft.h:1056-1060`，
「A -> B -> C 变成 A -> C」）接走。

**实测**：36 次删除（本次运行 4 次，其余为探针 append 的早前累积，见 §4），`ctrl_in` 非空 **0** 次；
而其中 **24/32** 带 `order_in`（最多 9 条），也就是 **order 那一半本来就有接收者**，
这正是它从不需要交接循环的原因。

### ③ inline splice 删调用节点（`src/kernel/runtime/draft_inline.cpp:2925`）——**显式接管**

`draft.eraseNode(funcNodeId)` 之前，等待已经被两处显式接过：

- 调用节点的 ctrl 前驱并进 `orderPreds`，交给顺序边拼接（`:2802-2807` → `:2814`）：
  ```
  :2802  std::vector<gc_node_ref_t> orderPreds = ctrlPreds;
  :2803  for (gc_node_ref_t pred : callOrderInputs) { ... }
  :2814  addSpliceOrderEdges(transaction, slotsBefore, callBlockRegion, orderPreds, orderFollowers);
  ```
- 调用节点的**用户**在删之前已被 `replaceAllCtrlUses` 改指到 body 的收尾（`:2866-2873` 的注释原文：
  「`replaceAllCtrlUses` above has already given each of them the body's completion to wait on」），
  所以删的那一刻**用户必为空**。

**实测**：105 次删除，`ctrl_in` 非空 73 次，其中 **19 次 `ctrl_in` 不包含于 `sync_in`**
（例：`node=39 sync_in=[38] ctrl_in=[38,37]`、`node=41 sync_in=[95] ctrl_in=[93,95]`、`node=2 sync_in=[] ctrl_in=[8]`），
但 **105/105 次三类用户全空** ⇒ 接收者不是“没有”，而是**早一步在同一个函数里**。

### ④ `GraphDraft::closeChainOver` 的第二半（`draft.cpp:1635-1679`）——**显式接管**

重写规则命中后，左值里被右值丢弃的项要“把链合上”（`writings_driver.cpp` 的 `draft_.closeChainOver(inside)`），
它的交接有两个半边：前半给自己的 sync 后继（`:1565-1608`），**后半 `keepWaiting` 给“等过它、或什么都没等”的用户**，
而这一半**两批用户都遍历、两种入边都写**：

```
:1668  for (gc_node_ref_t pred : ctrlInputs) {
:1669      if (survives(pred, user)) {
:1670          nameControlPair(user, pred);
:1674  for (gc_node_ref_t user : ctrlUsers) { keepWaiting(user); }
:1677  for (gc_node_ref_t user : syncUsers) { keepWaiting(user); }
```

**实测**：645 次，`ctrl_in` 非空 17 次，**16 次 `ctrl_in` 不包含于 `sync_in`**，其中 **4 次还有用户**，全部同形
（同一用例在 4 条管线上各跑一次，节点号一致）：

```
[sweep-probe] kind=close node=20 sync_in=[] ctrl_in=[17,15,18] order_in=[] ctrl_users=[0]
```

`ctrl_users=[0]` 里的 `0` 是**图自己的入口节点**：它等过节点 20，于是 `keepWaiting(0)` 把 17/15/18
写成 `0` 的 ctrl 入边 ⇒ **接收者就在那 4 行里**。

### ⑤ `eraseUnused`（`src/kernel/runtime/writings_driver.cpp:168-199`）——**构造性安全**

它能走到 `draft_.eraseNode(node)`（`:196`）的前提是 `unused(node)`（`:159-162`），而 `unused` 要求
**norm / with / ctrl / sync 四类用户全空**。一个没人读、也没人等的节点，它的 ctrl 入边只曾给它自己排序；
删它不改变任何**还活着**的两处访问的次序，它唯一可能带走的是链位，而那由 `eraseNode` 的 `closeChainOver` 交出去。

**实测**：约 3140 次删除，`ctrl_in` 非空 168 次，**153 次 `ctrl_in` 不包含于 `sync_in`**，
但 **有用户的行数 0**。

## 2 读数表（五处，原样）

| 处 | 事件数 | `ctrl_in` 非空 | `ctrl_in ⊄ sync_in` | 有 user | 结论 |
| --- | --- | --- | --- | --- | --- |
| ① `eraseOrphanedChainGates`（`draft.cpp:2499`） | 37 | 3 | **0** | 2（均 `ctrl==sync`） | **后果为零**：等待集合恒等于链前驱 |
| ② `dissolveUnorderedGates`（`draft.cpp:2631`） | 36※ | 0 | 0 | 0 | **构造性安全**：入口 `:2649-2650` 挡掉带 sync/ctrl 的 |
| ③ inline splice 删调用（`draft_inline.cpp:2925`） | 105※ | 73 | 19 | **0** | **显式接管**：`orderPreds`→`addSpliceOrderEdges:2814`；用户 `replaceAllCtrlUses:2866-2873` 提前改指 |
| ④ `closeChainOver` 第二半（`draft.cpp:1635-1679`） | **645** | 17 | 16 | **4** | **显式接管**：`:1668-1672` 把 `syncInputs` 与 `ctrlInputs` 都写成用户的 ctrl 入边 |
| ⑤ `eraseUnused`（`writings_driver.cpp:159-162`） | ~3140※ | 168 | 153 | 0 | **构造性安全**：`unused()` 要求四类用户全空 |

※ 见 §4：这三格的数字里含探针 append 的早前运行，按 `kind` 归属可靠，`kind=close` 只在本轮二进制里存在。

## 3 判据（入册版）

**真缺口的判据是两条同时成立，不是一条：**

```
ctrl_in（或 ordered_srcs）⊄ sync_in   且   users ≠ ∅
```

- 只数前面一半会得到 **73 + 4 行假阳性**（③ 的 73 行与 ④ 的 4 行）：那是**设计让等待先被接管**的地方，
  不是漏交。
- `users` **包含图自己的命名节点**（`GraphDraft::namesNode`，`writings_driver.cpp:158`）：
  **入口/出口是合法接收者，不许排除**——④ 的 4 行正是这种。
- 一句话记法：**等待有没有接收者，取决于它曾把谁排序（`users`），而不取决于它自己带着什么边。**

## 4 样本边界（诚实写）

- 读数只在 **`test/plans/feat/opt` 整个计划目录**上取，`-NoBuild`、`-Jobs 16`；探针在两轮之前已编进该检出。
- 探针在**主机检出的 `out/sweep-probe.log` 上是 append 的**：本次拉回 4004 行，混有前几轮的
  `kind=dissolve`（36）与 `kind=inline`（105）。**按 `kind` 归属可靠**——`kind=close` 只在本轮二进制里存在，
  所以 645 全是本轮；但 ②③ 的绝对数不是本轮的数。
- 那一轮 **exit 1**：计划里有用例红，而**探针往 stderr 写行本身可能造成部分红** ⇒ **这批红不作树的读数**。
- **未测**：本计划以外的 `feat/linear`、`feat/trans` 等目录里 `closeChainOver` 的触发数；②③ 之外的
  “删除者”没有穷举，只查了 `git grep -n 'closeChainOver' -- src` 给出的调用面。

## 5 一句判词

**这一族今天真缺口 0 处：四处里两处（②⑤）是设计让它为零、两处（③④）是显式交接、一处（①）是集合恒等。**
⇒ 没有代码要改，只有判据要改。

这一页之所以配写，只因为**五格都测过**：少测任何一格就写“没有缺口”，和把“没走到”当成“没有”是同一种错
（`draft_inline.cpp:1543-1546` 的注释里记着一次这样的代价：`closeChainOver` 判错块，语句只留下 ORDER 边，
效果掉出执行而图仍过封印检查）。