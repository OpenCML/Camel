# 2026-11-30 建图期没有可用的区域包含入口：`ControlRegions` 只吃冻结图

本页记一条**结构缺口**，不改代码。结论先行：

> **`within(inner, outer)` 已经在 `control_regions.h` 里；但 `ControlRegions` 只能从冻结的
> `GCGraph` 造出来。建图过程中（`valueVersionOf` 所在的位置）拿不到它，于是"读是否落在某个
> `Loop` 的区域里"这个问题，在建图期没有合法入口。**

## 一、现象：读拿到的"写者"是整个 `Loop`

`fannkuch_v1_original.cml` 在同一块里写 `count[rr]`（`:84`）再读它（`:85`）。探针原文：

```
[probe-rw] recordWrite var=9390 exit=9425 throughCallee=1 exitKind=15
[probe-vv] in var=9390 carried=0
[probe-vv] B null-at-call-values var=9390 modifier=9425 modifierKind=15 modifierTypeIsCell=0
```

`node_kind.h:40-68` 里 `Join=7, Call=8, Func=10, Oper=11, Gate=13, Dref=14, Loop=15`。⇒ `modifierOf(count)`
在 `:85` 那个读上给回 **`Loop` 节点 9425**（`throughCallee=1`：区域合并那次登记），既不是调用也不是 cell；
`valueVersionOf` 里它不命中"写产生值"（`:908`）、不命中 `Call`（`:922`/`:943`），落到 `:946 return nullptr`
⇒ 读只剩"排在写之后"的控制边，而"写"是**整个循环** ⇒ 读被排到循环之后，循环体里读到入口版本。
`std::jgir` 里同一件事的入边：`g3n89 gets <- g3n75[:var/new], g3n81[LOOP while], g3n108[BRCH]`。

## 二、现成能力（都已存在，不用造）

`src/kernel/include/camel/runtime/control_regions.h`：

- `:43-47` `uint32_t controlOf(gc_node_ref_t node) const` —— 节点所在的最内层控制区域；
- `:49-52` `uint32_t parentControl(uint32_t control) const` —— 区域 → 外一层控制区域；
- `:53-60` `bool within(uint32_t inner, uint32_t outer) const` —— **现成的包含谓词**，注释原文：
  *"`inner` is `outer` or lies in it (0 is the body: everything lies in it)"*。

所以"读是否在那个 `Loop` 的 Cond/Body 里"语义上早有答案：`controlOf(read)` 取最内层区域，
`within(它, loop 的 Cond 或 Body 区域)` 一问即可。

## 三、缺口（本页的价值所在）

`ControlRegions` 的构造函数是 `explicit ControlRegions(const GCGraph &graph)`（`:36`），类头注释
（`:33-35`）写明它是 *"The tree of a frozen graph, which is a fact of it"*；而 `valueVersionOf` 跑在
**封存之前**，那时只有 `DraftGraphBuilder` 与 draft 句柄。全仓建图侧只有一处引用，且不是构造：
`git grep -n 'ControlRegions' -- src/compile/src/gir` 只回 `builder_diagnostics.cpp:820` 的
`runtime::ownsControlRegions(header->kind)`。

⇒ **建图期没有任何地方持有一份 `ControlRegions`**，`within`/`parentControl` 在这里不可调用。

## 四、三条路与各自踩的红线

1. **给 `ControlRegions` 加 draft 读法**（或让 `Builder` 持有 draft 版区域信息）—— 改结构：动
   `control_regions.h` / `Builder` 接口，不属于"一处修"。
2. **在建图期直接读两张表**（`view_->region(...).parent` 与 `tree_->enclosing`）自己上溯 ——
   `parentControl` 存在的意义正是把这两张表接好，绕过它等于在第二个地方回答同一个问题。
3. **把判断推迟到封存之后**（图已冻结、`ControlRegions` 可用）—— 位置从"版本选择"变成"封存后的改图"，
   改点的性质变了，不是同一个修。

## 五、边界

本页不改代码、不新增谓词、不碰 `control_regions.h`/`graph_view`/`Builder` 的接口。结论是一张**结构卡**：
`control_regions.h` 需要给 draft 一份读法（或说明建图期该问谁），由作者/决策者定；在此之前，
"读在循环体内该拿哪一版"这个问题在建图期无法合法回答。