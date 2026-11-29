# 内联之后，等待被搬到了哪里：卡 5 的假说被三次测量清掉，真凶在提交那一步

## 这件事是什么

一张卡的前提是"搬/删/拷节点的人没有把等待一起搬过去"：`std::cxx::inline` 把 `ign2` / `rec0$spec0`
的节点拷进 `line2`，拷进来的语句不再等调用原来的那条链，于是 `std::opt` 和 `opt::inline` 各自拒绝一次：

```
p2  std::opt  exit 1     node 24 (:brch) 与 node 65 (:var/get) 无序    p2.cml:69:14
p2  opt::inline exit 1   node 7 (:var/get) 与 node 56 (:op/assn_l) 无序  p2.cml:58:7
```

这张页记的不是"怎么修"，是三件事：**这条假说被哪三次测量清掉**；**等待真正在哪一行掉的**；
以及**两处判据为什么互相矛盾、而它并不是这个缺陷的原因**。

> **一句话结论（别读成内联器的页）**：本页的结论是**"等待在 `dissolveUnorderedGates` 交出
> 纯转发位置时丢失"**；**卡 5 的原命题（内联器拷节点时没把等待搬过去）已被三次测量证伪**，
> 页里所有关于 `draft_inline.cpp` 的段落都是在**排除**它，不是在指认它。

## 一、三次测量，把"搬的人没搬等待"清掉

全部读数来自同一次运行（`-Plan test/plans/probe/p2.plan.toml -Tier fast`，`line2` 一张图，
打点全部 env 门控、只读、跑完 `git checkout --` 还原）。

**（1）搬运当时，等待确实交出去了。** `draft_inline.cpp` 的 splice 收尾处打点，41 次内联每次都是：

```
[SPLICE] end slotsBefore=62 nodes=63 placeUser=24 alive=1 waitsOnTail=1 waitsOnHead=1
```

`waitsOnTail=1` 就是"内联体的尾把调用在链上的位置接住了"——交付成功，`callHasSyncPlace` 那条路
（`draft_inline.cpp:2948-3013`）生效；41 次里 `syncPlace=1` 也是 41 次。

**（2）之后每一轮、每一个阶段，等待都还在。** 按 Lead 的三时刻协议，同轮内打、带 tag：

```
[WAIT] r0-inline    brch 24 r0 ctrl_in=2 sync_users=0 ctrl_users=2      ← 内联当轮就是 2
[WAIT] r10-dce      brch 24 r0 ctrl_in=2 sync_users=0 ctrl_users=2
[WAIT] beforeFinish brch 24 r0 ctrl_in=2 sync_users=0 ctrl_users=2
[WAIT] finishIn     brch 24 r0 ctrl_in=2 sync_users=0 ctrl_users=2
```

两个前驱是 `17`（调用之前的语句）与 `70`（内联体尾所在 Inline 区 `r4 of=70` 的那个 GATE）。
**没有任何一个阶段出现 1。**

**（3）两个 reduce 与 `eraseNode` 都没有动它。**

- `reduceControlDependencies`（`control.cpp:135-306`）：全 run 782 条 `[REDUCE] ctrl` 归约里，
  `target=24` **一条都没有**；`reduceOrderDependencies` 对他图的 Gate 删过 order 边，`line2` 的
  BRCH（`GCNodeKind::Brch`，6）没有。
- `GraphDraft::eraseNode`（`draft.cpp:1983`）：对"有 ctrl 用户"的节点打点，**全 run 命中 0 次**。

⇒ 一个提前写好的候选（`spliceFollowerNeedsOrder`，给"自带 region 的跟随者"按 effect 汇总判要不要
补齐等待）在这三项读数下是**行为空操作**：它改的不是出事那条路。已在工作树里实现、验证、
`git checkout --` 撤回，没有留下提交。

## 二、真正丢掉等待的那一步

`finish` 是 `rewriteReachableGraphs(…, "std::cxx::order", 两个 reduce …)`，它在 6 次调用里
**只有 2 次走到了 `finishOut`**：`ctrl_in=2` 的那次没有 `finishOut`，是当场抛的拒绝。
于是把"从 draft 写回图"这一步拆开打点——`RuntimeGraphDraftSession::commit()` 在提交前会做四件事
（`src/kernel/runtime/draft_session.cpp:1774-1781`）：

```cpp
const bool written    = draft.mutations() > entry.deliveredMutations;
const bool normalized = draft.writings().empty() && draft.normalizeChainPlaces() > 0;
const bool dissolved  = draft.dissolveUnorderedGates() > 0;
const bool rehomed    = draft.rehomeOrderEdges() > 0;
```

四步之间各打一次 `line2` 的读数，在一次提交里拿到完整翻转：

```
[COMMIT] 0-before   node=24 kind=6  region=0 ctrl_in=70,17,                     ← 等待在
[COMMIT] 0-before   node=70 kind=13 region=4 ctrl_in=            ctrl_users=24,27,33
[COMMIT] 1-normalize node=24 kind=6 region=0 ctrl_in=70,17,                     ← 仍在
[COMMIT] 1-normalize node=70 kind=13 region=4 ctrl_in=            ctrl_users=24,27,33
[COMMIT] 2-dissolve node=24 kind=6 region=0 ctrl_in=17,                         ← 掉了：70 没了
[COMMIT] 3-rehome   node=24 kind=6 region=0 ctrl_in=17,
```

**第一个 `2 → 1` 落在 `2-dissolve`：** `GraphDraft::dissolveUnorderedGates()`
**`src/kernel/runtime/draft.cpp:2591`**（入口 `src/kernel/runtime/draft_session.cpp:1776`）。

`70` 在这张图里是一个 **GATE（kind 13）、位于 Inline 区 `r4`**，它有 **ctrl 用户**（`24,27,33` ——
BRCH 与两个 arm 的入口都等它），但在这次提交时它自己**既没有 sync 前驱、也没有 ctrl 前驱**
（`ctrl_in=` 空）。于是它在 `draft.cpp:2610-2612` 的判据下算"纯转发"：

```cpp
if (!h || h->kind != GCNodeKind::Gate || !syncInputsOf(id).empty() ||
    !ctrlInputsOf(id).empty() || normInputsOf(id).empty()) {
    continue;          // 有 sync 前驱的 GATE 不删（edges.cn.md:54）；有 ctrl 前驱的不删；没有 norm 输入的不删
}
```

再往下，`dissolveUnorderedGates` 唯一"把位置交出去"的分支是 `holdsEffectPlace`（`:2669-2672`）：

```cpp
const bool holdsEffectPlace =
    normUsersOf(id).empty() && withUsersOf(id).empty() &&      // ← 要求"没有读者"
    normUsersOf(value).size() + withUsersOf(value).size() == 1 &&
    carriesOrdering(*this, value);
```

`70` 是**转发内联体结果的那个 GATE**：它有 norm 用户（它的值就是内联体的结果，被外层读），
所以 `holdsEffectPlace` 为假，走的是纯转发那条：`replaceAllValueUses(id, value)` + `eraseNode(id)`。
**`eraseNode` 把节点连同"它是谁的等待"一起删掉**，而纯转发那条路**没有把 ctrl 用户接过去**——
`24` 的 `ctrl_in` 从 `{70,17}` 变成 `{17}`，`70 → 27`、`70 → 33` 同样消失。
这就是"删节点的人没有把等待搬过去"，位置不是内联器，是**提交时的 gate 溶解**。

写图那一步是清白的：`graph.cpp:1407-1408` 忠实地写 `draft.ctrlInputsOf(...)`
（`appendInputs(..., "control")`，给不出运行时节点就 `GUARD` 抛），`graph.cpp:1880-1885` 还逐边比一遍。
**等待在进编码器之前就已经没了。**

### 反向读数：把这一步跳过，等待回来了——但它自己会撞上封存检查

同一个探针里把 `dissolveUnorderedGates` 对 `line2` **临时跳过**（只读，跑完还原），三处读数：

```
[COMMIT] 2-dissolve node=24 kind=6 region=0 ctrl_in=70,17,      ← 等待没被删
[ENCODE] brch draft=24 ref=24 ctrl_in=70,17,                     ← 落进图里的 24 也带着 70
( ):?:?: [Error]: Runtime graph 'line2' has GATE node 70 without a wait:
          no sync predecessor and no control input.               ← 换成另一条拒绝
          (name=RuntimeDiag::PassInternalError, code=0x0400000C)
```

**这是"这是它"而不是"这也是它"的那条读数**：跳过溶解，`70` 与 `70 → 24` 都活到终图；
而 `p2 [std::opt]` **仍然红**，只是红法换了一条——`70` 是个自己的确没有等待的链位 GATE，
留在图里就撞 `graph.cpp` 的 "GATE node N without a wait"。其余读数逐条对得上基线
（`default` / `std::nvm` / `std::cxx::inline` exit 0 且 15 行、`growth_budget=0` 与
`constant_budget=0` exit 0 并照旧报 `OptimizationStoppedShort`、`opt::inline` 仍是
`PassEffectOrder`），**只有 `line2` 的提交形态变了**。

⇒ 两半是同一件事的两面：**溶解它**（现状）就丢掉别人的等待；**留着它**就得到一个没有等待的 GATE。
所以 (a)"只加一条不删"单独并不成立——`70` 的"位置"要么有人接（(b)），要么这条判断整体归到
`arrangeable.h` 一处（(c)）。

## 三、两处判据为什么互相矛盾，而它并不是这个缺陷的原因

这条卡之前记过一处矛盾，这里补完整：

1. **`splicedBodyNeedsOrder` 的一刀切**：`draft_inline.cpp:1843-1850` 对所有"拥有 region 的 kind"
   直接答"不需要补 order"（`nodeOwnsRegions(header->kind)` 提前返回 false）；
   而 `src/kernel/facts/include/camel/facts/arrangeable.h:94-95` 说"分支与循环代表它们里面跑的东西：
   它们的项是 arms 与 regions 上节点的合取"。两处对"一个 BRCH 要不要被排在 body 之后"
   给了不同的答案。
2. **溶解判据里"没有等待"与"不是别人的等待"被当成一件事**：`draft.cpp:2605-2612` 的注释写
   "A gate with neither waits on nothing, and is plain forwarding"——它读的是 GATE **自己的**
   sync/ctrl 前驱，而"它是不是**别人**的等待（有没有 ctrl 用户）"根本没进判据。
   `arrangeable.h` 的那句话反过来读就是：一个节点就算自己不等谁，只要别人等它，它就**有一个位置**，
   不能当纯转发删掉。
3. **设计文档只写了 sync 那一半**：`docs/design/effects/edges.cn.md:54`（第 3 条）说
   "`GATE` 本身不能删除、也不能被它的输入替换……除非它的同步前驱已经不存在"，
   `:56`（3.1）补了"没有前驱的 `GATE` 会被封存检查拒绝（GATE node N without a wait）"——
   **两句话讲的都是 sync 前驱；ctrl 前驱、以及"ctrl 用户"这一侧，文档没有话。**
   当前实现把 ctrl 前驱也算进去（`draft.cpp:2611`），却对 ctrl **用户**不算。

**为什么它不是这个缺陷的原因（已实测，不是推理）**：即使按"BRCH 拥有 region 就该被补 order"去改
`splicedBodyNeedsOrder`，出事的这次 splice 走的是 `callHasSyncPlace` 那条路（41/41 次 `syncPlace=1`），
根本进不到 `splicedBodyNeedsOrder` 那个判据；实测该候选实现后 `p2` 两个红逐字节不变。
**所以第 1 条矛盾是真的，但它与这条红无关**——真凶是上面第二节那条"删节点的路径"。

## 待作者裁定

一句话：**"一个自己不等任何人、但别人在等它的 GATE"，该按什么处理？** 三种答法互斥：

- **(a) 不删。** `dissolveUnorderedGates` 的判据再加一项"没有 ctrl 用户"（`draft.cpp:2610-2612`），
  这样一个"位置 GATE"留在图里，`24` 继续等它。
- **(b) 删，但把位置交出去。** 把 `holdsEffectPlace`（`:2669-2672`）从"没有读者"推广到
  "有 ctrl 用户但自己不等"：`replaceAllValueUses` 之后，把 ctrl 用户的前驱从 `70` 改成
  `70` 读的那个值（或它的效应节点）——即 `:2644-2659` 那段"位置交给效应本身"的规则，只是触发面更宽。
- **(c) 这条判断不归溶解这一步。** 由 `arrangeable.h` 给一个 kind 级回答（"这个节点是不是一个位置"），
  `dissolveUnorderedGates` 与 `draft.cpp:2499` 的 `eraseOrphanedChainGates` 都读它，
  而不是各自拼条件——后者对 ctrl 前驱的处理也不一样（它会把位置交给 ctrl 用户，`:2562-2581`）。

裁定要落的两件事：**(1)** 选 a/b/c 哪个；**(2)** "有 ctrl 用户就算位置"这句话写进
`arrangeable.h` 还是写进 `edges.cn.md` 第 3 条与 3.1（`:54`/`:56`，两处现在都只讲 sync 那一侧）。

## 附：读数与状态

- 打点全部 env 门控、只读语义（`CAMEL_ROUND_WAIT_TRACE` / `CAMEL_REDUCE_TRACE` 之外的代码路径未改），
  跑完 `git checkout --` 还原，工作树只剩探针文件，零提交、未推未合。
- 基线：`-Plan @('test/plans/probe/p2.plan.toml','test/plans/feat/opt','test/plans/feat/linear') -Tier fast`
  ⇒ `[SUMMARY] total: 2386, pass: 2382, fail: 0, skip: 2, known: 2`，`RUN_EXIT=0`。
- 探针图：`line2` 在 `finish` 前 129 节点 / 10 region，`brch 24` 的 ctrl 前驱 `{17,70}`，
  `70` = `inline r4 of=70` 的尾 GATE。
## 答复（决策者，2026-11-30）

**选 (c)，删除时的动作照 (b)。** "这个节点是不是一个位置"只有一处回答：`arrangeable.h` 给出 kind 级的判断，并补上"别人在等它"这一侧——一个节点自己不等任何人，但有 ctrl 用户，它就是一个位置。`dissolveUnorderedGates` 与 `eraseOrphanedChainGates` 都读这一个回答，不再各自拼条件。删掉一个位置时，两处做同一件事：把位置交给它转发的那个值的效应节点，让等它的用户改等那个效应——就是 `eraseOrphanedChainGates` 今天已经在做的（`draft.cpp:2562-2581`），推广到溶解那一步。不选 (a)：留下只为占位的 GATE，会让后续每一个遍都要认出"这是个占位的"。

**规则写在设计里**：`docs/design/effects/edges.cn.md` 第 3 条与 3.1 补上 ctrl 一侧——"一个节点只要有别的节点在等它，它就占着一个位置；删除它的遍必须把这个位置交给它所转发的效应，不能让等它的节点失去前驱"。`arrangeable.h` 是这条规则的实现，注释指回设计。

验收照本页第二节的 `p2` 两红：`std::opt` 与 `opt::inline` 都不再拒绝，`feat/opt` 逐名 0 新红。
